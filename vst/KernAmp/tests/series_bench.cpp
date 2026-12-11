// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// series_bench (2026-12-11, round C, docs/ROUNDS.md C4): N instances in series on one track, the way a host runs them --
// one audio thread calls each instance in turn for every buffer -- without and with the DSP thread (DspPipeline.h, the
// plug-in's "DSP Thread" option). Reports the wall time per buffer against the buffer's own duration (the chain is real
// time if it fits), blocks over that budget, and checks that the threaded output of every instance is its direct output
// delayed by exactly one buffer (bit for bit). Needs your own data (BYOF/BYOR), like dsp_bench:
//
//   series_bench <segDir> <unpack-dir> <rig.kipr> [instances=4] [block=512] [seconds=10]
//
// Every instance gets the same test tone (the CPU an emulated DSP needs hardly depends on its input, and that way each
// instance's threaded output can be checked bit for bit against its direct output). Offline engines (warmed
// synchronously first), so both modes render the same frames.
#include "KemperCore.h"
#include "DspPipeline.h"
#include "panel/RackEngine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

using namespace kernamp;
using clk = std::chrono::steady_clock;

struct Inst {
  RackEngine e;
  std::vector<int32_t> l, r;
  void render(const int32_t* in, int32_t* outL, int n) {
    if (KemperCore* c = e.BeginBlock(true)) {
      if ((int)l.size() < n) { l.resize((size_t)n); r.resize((size_t)n); }
      c->renderBlock(in, l.data(), r.data(), (size_t)n);
      std::copy(l.begin(), l.begin() + n, outL);
    } else {
      std::fill(outL, outL + n, 0);
    }
    e.EndBlock();
  }
};

struct RunResult { double wall = 0, worst = 0; size_t over = 0, blocks = 0; std::vector<std::vector<int32_t>> out; };

static RunResult run(const char* seg, const char* fw, const char* rig, int nInst, int block, double seconds, bool threaded) {
  std::vector<std::unique_ptr<Inst>> inst;
  for (int i = 0; i < nInst; ++i) {
    inst.push_back(std::make_unique<Inst>());
    RackSettings s; s.segDir = seg; s.fwDir = fw; s.rigPath = rig;
    inst.back()->e.Configure(s);
    inst.back()->e.BeginBlock(true);   // warm synchronously, outside the timing
    inst.back()->e.EndBlock();
  }
  std::vector<std::unique_ptr<DspPipeline<int32_t>>> pipe;
  if (threaded)
    for (int i = 0; i < nInst; ++i) {
      pipe.push_back(std::make_unique<DspPipeline<int32_t>>());
      Inst* p = inst[(size_t)i].get();
      pipe.back()->Start(1, 1, block, 44100.0, [p](const int32_t* const* in, int32_t* const* out, int n, const NoCtx&) { p->render(in[0], out[0], n); });
    }
  RunResult res;
  res.out.assign((size_t)nInst, {});
  const size_t frames = (size_t)(seconds * 44100.0);
  std::vector<std::vector<int32_t>> buf((size_t)nInst + 1, std::vector<int32_t>((size_t)block));
  size_t done = 0, ph = 0;
  while (done < frames) {
    const int n = (int)std::min<size_t>((size_t)block, frames - done);
    for (int s = 0; s < n; ++s) buf[0][(size_t)s] = (int32_t)(0.1 * 8388607.0 * std::sin(2 * M_PI * 110.0 * (double)(ph++) / 44100.0));
    const auto t0 = clk::now();
    for (int i = 0; i < nInst; ++i) {
      if (threaded) {
        const int32_t* in[1] = {buf[0].data()};
        int32_t* out[1] = {buf[(size_t)i + 1].data()};
        pipe[(size_t)i]->Process(in, out, n);
      } else {
        inst[(size_t)i]->render(buf[0].data(), buf[(size_t)i + 1].data(), n);
      }
    }
    const double dt = std::chrono::duration<double>(clk::now() - t0).count();
    for (int i = 0; i < nInst; ++i) res.out[(size_t)i].insert(res.out[(size_t)i].end(), buf[(size_t)i + 1].begin(), buf[(size_t)i + 1].begin() + n);
    res.wall += dt;
    if (done >= 44100) {   // after the first second
      const double load = dt / ((double)n / 44100.0);
      res.worst = std::max(res.worst, load);
      res.over += load > 1.0;
      ++res.blocks;
    }
    done += (size_t)n;
  }
  for (auto& p : pipe) p->Stop();
  return res;
}

int main(int argc, char** argv) {
  if (argc < 4) { fprintf(stderr, "usage: series_bench <segDir> <unpack-dir> <rig.kipr> [instances=4] [block=512] [seconds=10]\n"); return 2; }
  const int nInst = argc > 4 ? atoi(argv[4]) : 4;
  const int block = argc > 5 ? atoi(argv[5]) : 512;
  const double seconds = argc > 6 ? atof(argv[6]) : 10.0;
  const RunResult a = run(argv[1], argv[2], argv[3], nInst, block, seconds, false);
  const RunResult b = run(argv[1], argv[2], argv[3], nInst, block, seconds, true);
  // each threaded instance: its direct output, one buffer late
  bool same = true;
  for (int i = 0; i < nInst && same; ++i) {
    const size_t lag = (size_t)block, n = a.out[(size_t)i].size();
    for (size_t s = 0; s + lag < n && same; ++s) same = a.out[(size_t)i][s] == b.out[(size_t)i][s + lag];
    for (size_t s = 0; s < lag && s < n && same; ++s) same = b.out[(size_t)i][s] == 0;
  }
  printf("%d instances in series, block %d, %.0f s\n", nInst, block, seconds);
  printf("  direct:     %.2fx real time, worst block %.0f %%, %zu / %zu blocks above 100 %%\n", seconds / a.wall, 100 * a.worst, a.over, a.blocks);
  printf("  DSP thread: %.2fx real time, worst block %.0f %%, %zu / %zu blocks above 100 %%\n", seconds / b.wall, 100 * b.worst, b.over, b.blocks);
  printf("  every instance's threaded output = its direct output one buffer late: %s\n", same ? "yes (bit for bit)" : "NO");
  return same ? 0 : 1;
}
