// DspPipeline: runs an instance's DSP on its own thread, one host buffer behind (2026-12-11, round C, docs/ROUNDS.md C4).
//
// Why: a host calls every plug-in on one track in series on one audio thread, so N KernAmp instances on a track need N
// emulated DSPs' worth of time inside one buffer (the M1 fits about 4-6 at 512 frames; fewer at small buffers). With this
// option each instance hands its buffer to its own worker thread and returns at once with the result of the PREVIOUS
// buffer: the instances of a track then run side by side on as many cores as there are, for one buffer of added latency
// (reported to the host, which lines the track up). OFF by default (host parameter "DSP Thread").
//
// How (all of it here, no plug-in or engine types, so tests/dsp_pipeline_test.cpp checks it without firmware):
//   Process(in, out, n), on the audio thread, n <= the block size given to Start:
//     1. wait until the worker has finished the job of the previous call (usually it has: it had a whole buffer);
//     2. take n frames from the output FIFO into `out` -- the FIFO holds exactly Latency() frames at this point (it starts
//        with Latency() zeros, and every call takes n and the job of every call puts n back), so the output is the input
//        delayed by exactly Latency() frames whatever the host's buffer sizes are;
//     3. copy `in` into the job buffers and wake the worker, which runs the callback on them and appends its output.
//   The audio thread and the worker never touch the FIFO or the job buffers at the same time (2. and 3. happen only
//   while the worker is idle; the worker touches them only between the wake-up and "done"), so they need no locks of
//   their own. A call with n above the block size (no host should) runs the callback directly, in place.
// Real-time: the worker asks for real-time scheduling (macOS time-constraint policy with the buffer period, Windows
// TIME_CRITICAL, Linux SCHED_FIFO if allowed; best effort: SetRealtimePriority). The handshake spins briefly before it
// sleeps on a condition variable, both ways.
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace kernamp {

// Best effort: real-time scheduling for the calling thread; periodSec = the host buffer's duration. Returns true if the
// system accepted it (DspPipeline.cpp: per platform).
bool SetRealtimePriority(double periodSec);

struct NoCtx {};

// Ctx: what the callback needs to know about each buffer besides the audio (taken on the audio thread with it)
template <typename T, typename Ctx = NoCtx>
class DspPipeline {
 public:
  // in: nIn channel pointers (a null channel reads as silence), out: nOut channel pointers, n frames
  using Fn = std::function<void(const T* const* in, T* const* out, int n, const Ctx& ctx)>;

  ~DspPipeline() { Stop(); }

  // Not real-time (allocates, may start the thread); call with no Process in flight. Keeps the thread if it runs.
  void Start(int nIn, int nOut, int blockSize, double sampleRate, Fn fn) {
    Wait();
    mNIn = nIn; mNOut = nOut; mBlock = blockSize > 0 ? blockSize : 1; mFn = std::move(fn);
    mPeriod = sampleRate > 0 ? mBlock / sampleRate : 0.01;
    mCap = 2 * mBlock + 1;
    mIn.assign((size_t)mNIn, std::vector<T>((size_t)mBlock, T(0)));
    mOut.assign((size_t)mNOut, std::vector<T>((size_t)mBlock, T(0)));
    mFifo.assign((size_t)mNOut, std::vector<T>(mCap, T(0)));
    mInPtr.assign((size_t)mNIn, nullptr);
    mOutPtr.assign((size_t)mNOut, nullptr);
    for (int c = 0; c < mNIn; ++c) mInPtr[(size_t)c] = mIn[(size_t)c].data();
    for (int c = 0; c < mNOut; ++c) mOutPtr[(size_t)c] = mOut[(size_t)c].data();
    ResetFifo();
    if (!mThread.joinable()) {
      mQuit = false;
      mThread = std::thread([this] { Run(); });
    }
  }

  bool Started() const { return mThread.joinable(); }
  int Latency() const { return mBlock; }   // frames the output trails the input by
  double LastWaitSec() const { return mLastWait.load(std::memory_order_relaxed); }   // the audio thread's last wait

  // Audio thread; nothing else running Process. Called with no worker job pending, it clears the delay line
  // (the next calls output Latency() frames of silence first).
  void ResetFifo() {
    Wait();
    for (auto& f : mFifo) std::fill(f.begin(), f.end(), T(0));
    mRd = 0;
    mWr = (size_t)mBlock;
  }

  void Process(const T* const* in, T* const* out, int n, const Ctx& ctx = Ctx()) {
    if (n <= 0) return;
    if (n > mBlock || !mThread.joinable()) {   // no host should; keeps the sound, loses the alignment for this call
      Wait();
      mFn(in, out, n, ctx);
      return;
    }
    const auto t0 = std::chrono::steady_clock::now();
    Wait();
    mLastWait.store(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), std::memory_order_relaxed);
    for (int c = 0; c < mNOut; ++c) {
      const auto& f = mFifo[(size_t)c];
      size_t rd = mRd;
      for (int s = 0; s < n; ++s) { out[c][s] = f[rd]; if (++rd == mCap) rd = 0; }
    }
    mRd = (mRd + (size_t)n) % mCap;
    for (int c = 0; c < mNIn; ++c) {
      if (in && in[c]) std::memcpy(mIn[(size_t)c].data(), in[c], sizeof(T) * (size_t)n);
      else std::fill(mIn[(size_t)c].begin(), mIn[(size_t)c].begin() + n, T(0));
    }
    mJobN = n;
    mJobCtx = ctx;
    {
      std::lock_guard<std::mutex> lk(mMx);
      mPending.store(true, std::memory_order_release);
    }
    mCv.notify_one();
  }

  // Until the worker's current job (if any) is done.
  void Wait() {
    if (!mPending.load(std::memory_order_acquire)) return;
    for (int i = 0; i < 2000; ++i)   // a few microseconds of spinning before sleeping
      if (!mPending.load(std::memory_order_acquire)) return;
    std::unique_lock<std::mutex> lk(mMx);
    mCv.wait(lk, [this] { return !mPending.load(std::memory_order_acquire); });
  }

  void Stop() {
    if (!mThread.joinable()) return;
    Wait();
    {
      std::lock_guard<std::mutex> lk(mMx);
      mQuit = true;
    }
    mCv.notify_all();
    mThread.join();
  }

 private:
  void Run() {
    SetRealtimePriority(mPeriod);
    for (;;) {
      {
        std::unique_lock<std::mutex> lk(mMx);
        mCv.wait(lk, [this] { return mQuit || mPending.load(std::memory_order_acquire); });
        if (mQuit && !mPending.load(std::memory_order_acquire)) return;
      }
      const int n = mJobN;
      mFn(mInPtr.data(), mOutPtr.data(), n, mJobCtx);
      for (int c = 0; c < mNOut; ++c) {
        auto& f = mFifo[(size_t)c];
        const T* o = mOut[(size_t)c].data();
        size_t wr = mWr;
        for (int s = 0; s < n; ++s) { f[wr] = o[s]; if (++wr == mCap) wr = 0; }
      }
      mWr = (mWr + (size_t)n) % mCap;
      {
        std::lock_guard<std::mutex> lk(mMx);
        mPending.store(false, std::memory_order_release);
      }
      mCv.notify_all();
    }
  }

  int mNIn = 0, mNOut = 0, mBlock = 1;
  double mPeriod = 0.01;
  size_t mCap = 3, mRd = 0, mWr = 0;
  Fn mFn;
  std::vector<std::vector<T>> mIn, mOut, mFifo;
  std::vector<const T*> mInPtr;
  std::vector<T*> mOutPtr;
  int mJobN = 0;
  Ctx mJobCtx{};
  std::atomic<bool> mPending{false};
  std::atomic<double> mLastWait{0.0};
  bool mQuit = false;
  std::mutex mMx;
  std::condition_variable mCv;
  std::thread mThread;
};

}  // namespace kernamp
