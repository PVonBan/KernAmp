// DspPipeline (DspPipeline.h): the threaded output equals the direct output delayed by exactly Latency() frames, for any
// mix of host buffer sizes up to the block size, with a stateful callback; silence first; a reset clears the delay line;
// a buffer above the block size runs in place. No firmware needed.
#include "DspPipeline.h"

#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

using kernamp::DspPipeline;

namespace {
int g_fail = 0;
void check(bool ok, const char* what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); g_fail += !ok; }

// a stateful "DSP": 2 in, 3 out, a one-pole filter and a running counter, so any reordering or dropped frame shows
struct Toy {
  double z = 0; long t = 0;
  void run(const double* const* in, double* const* out, int n) {
    for (int s = 0; s < n; ++s) {
      const double a = in[0] ? in[0][s] : 0.0, b = in[1] ? in[1][s] : 0.0;
      z = 0.9 * z + 0.1 * a;
      out[0][s] = z; out[1][s] = a - b; out[2][s] = (double)(t++);
    }
  }
};

bool runCase(int block, unsigned seed, bool fixed) {
  std::mt19937 rng(seed);
  const int total = 20000;
  std::vector<double> a(total), b(total);
  for (int i = 0; i < total; ++i) { a[i] = std::sin(0.01 * i) + 0.001 * (double)(rng() % 1000); b[i] = std::cos(0.003 * i); }
  // reference: direct
  Toy ref; std::vector<double> r0(total), r1(total), r2(total);
  { const double* in[2] = {a.data(), b.data()}; double* out[3] = {r0.data(), r1.data(), r2.data()}; ref.run(in, out, total); }
  Toy toy; DspPipeline<double> p;
  p.Start(2, 3, block, 44100.0, [&toy](const double* const* in, double* const* out, int n, const kernamp::NoCtx&) { toy.run(in, out, n); });
  std::vector<double> o0(total), o1(total), o2(total);
  int pos = 0;
  while (pos < total) {
    int n = fixed ? block : 1 + (int)(rng() % (unsigned)block);
    if (n > total - pos) n = total - pos;
    const double* in[2] = {a.data() + pos, b.data() + pos};
    double* out[3] = {o0.data() + pos, o1.data() + pos, o2.data() + pos};
    p.Process(in, out, n);
    pos += n;
  }
  const int L = p.Latency();
  bool ok = L == block;
  for (int i = 0; i < total && ok; ++i) {
    if (i < L) ok = o0[i] == 0 && o1[i] == 0 && o2[i] == 0;
    else ok = o0[i] == r0[i - L] && o1[i] == r1[i - L] && o2[i] == r2[i - L];
  }
  return ok;
}
}  // namespace

int main() {
  for (int block : {1, 7, 32, 64, 512, 4096}) {
    char what[96];
    snprintf(what, sizeof what, "block %d: fixed buffers = direct delayed by %d frames", block, block);
    check(runCase(block, 1u + (unsigned)block, true), what);
    snprintf(what, sizeof what, "block %d: random buffers 1..%d = direct delayed by %d frames", block, block, block);
    check(runCase(block, 7u + (unsigned)block, false), what);
  }
  {   // reset clears the delay line; a buffer above the block size runs in place
    Toy toy; DspPipeline<double> p;
    p.Start(2, 3, 16, 44100.0, [&toy](const double* const* in, double* const* out, int n, const kernamp::NoCtx&) { toy.run(in, out, n); });
    std::vector<double> one(16, 1.0), o0(64), o1(64), o2(64);
    const double* in[2] = {one.data(), nullptr};
    double* out[3] = {o0.data(), o1.data(), o2.data()};
    p.Process(in, out, 16);
    p.Process(in, out, 16);
    check(o2[0] == 0.0 && o2[15] == 15.0, "second buffer carries the first one's output");
    p.ResetFifo();
    p.Process(in, out, 16);
    check(o2[0] == 0.0 && o2[15] == 0.0, "after a reset: Latency() frames of silence");
    std::vector<double> big(64, 1.0);
    const double* inb[2] = {big.data(), nullptr};
    p.Process(inb, out, 64);
    check(o2[0] == 48.0 && o1[63] == 1.0, "a buffer above the block size runs in place (null channel = silence)");
    p.Stop();
    check(!p.Started(), "stop joins the worker");
  }
  printf("%s\n", g_fail ? "FAILED" : "all passed");
  return g_fail ? 1 : 0;
}
