// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// dsp_bench <segDir> <unpack-dir> <rig.kipr> [seconds] [block] [out.raw]: runs the plug-in's engine (RackEngine,
// same settings as the plug-in) on a test tone and reports how fast it renders: the real-time ratio
// (> 1 = faster than real time), the emulated MIPS, the DSP load and the idle-loop skips, i.e. what
// the DSP Info page shows. Portable (also built for Windows) -- for checking the engine's speed on a
// machine without a DAW in the way. out.raw: the main output, interleaved L/R int32, for comparing two builds
// bit for bit (an optimisation must not change it). It also lists the blocks above 100 % with their start frame.
#include "panel/RackEngine.h"
#include "disasm.h"
#include "opcodes.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace kernamp;
#include "dsp56kEmu/jit.h"
#include <set>
#ifdef KERNAMP_PERIPH_STATS
namespace dsp56k { extern uint64_t g_periphMinSource[6], g_periphDelaySum[6], g_skipStats[6]; }
#endif

int main(int argc, char** argv) {
  if (argc < 4) { fprintf(stderr, "usage: dsp_bench <segDir> <unpack-dir> <rig.kipr> [seconds=10] [block=512] [out.raw]\n"); return 2; }
  const double seconds = argc > 4 ? atof(argv[4]) : 10.0;
  const size_t block = argc > 5 ? (size_t)atoi(argv[5]) : 512;
  dsp56k::g_jitTrace = true;
  RackEngine e;
  RackSettings s;
  s.segDir = argv[1];
  s.fwDir = argv[2];
  s.rigPath = argv[3];
  e.Configure(s);
  if (!e.HaveRig()) { fprintf(stderr, "rig not loaded: %s\n", e.Error().c_str()); return 1; }
  using clk = std::chrono::steady_clock;
  const auto t0 = clk::now();
  e.BeginBlock(true);   // offline: warms synchronously
  e.EndBlock();
  const double warm = std::chrono::duration<double>(clk::now() - t0).count();
  if (e.GetStatus() != RackEngine::kReady) { fprintf(stderr, "engine not ready (status %d) %s\n", e.GetStatus(), e.Error().c_str()); return 1; }
  size_t frame0 = 0;   // the measurement below covers the timed part only, not the boot and rig load
  if (KemperCore* c = e.BeginBlock(true)) { c->resetMeasurement(); frame0 = c->frameCount(); }
  e.EndBlock();
#ifdef KERNAMP_PERIPH_STATS
  for (int i = 0; i < 6; ++i) dsp56k::g_periphMinSource[i] = dsp56k::g_periphDelaySum[i] = dsp56k::g_skipStats[i] = 0;
#endif
  // measurement (round B): KERNAMP_TUNERPROBE=1 puts the mode knob on TUNER and hands the DSP's reports to the engine
  // after every block (with KERNAMP_DSPLOG=1 they are listed at the end); KERNAMP_BENCHHZ sets the test tone (110 Hz)
  const bool tunerProbe = [] { const char* t = std::getenv("KERNAMP_TUNERPROBE"); return t && *t == '1'; }();
  const double toneHz = [] { const char* t = std::getenv("KERNAMP_BENCHHZ"); return t && *t ? atof(t) : 110.0; }();
  if (tunerProbe) { e.SetMode(1); e.Idle(0); }
  // round C (2026-12-11): KERNAMP_BENCHSWITCH=<rig2.kipr> changes rigs into the running engine every 2 s from 2 s on (rig2,
  // back, ...), the way the panel does (SelectRig + Idle -> ChangeRig), and reports the worst block in the 0.5 s after each
  const char* const switchRig = std::getenv("KERNAMP_BENCHSWITCH");
  const std::string rigA = argv[3];
  size_t nextSwitch = 2 * 44100, switchCount = 0, switchOver = 0, switchUntil = 0;
  double switchWorst = 0, curWorst = 0;
  size_t curWorstAt = 0, changeAt = 0;
  unsigned long long curBlocks = 0, curWorstBlocks = 0;
  std::vector<int32_t> in(block), l(block), r(block);
  FILE* raw = argc > 6 ? fopen(argv[6], "wb") : nullptr;
  std::vector<size_t> overFrames;   // start frame of each block above 100 % after the first second
  const size_t frames = (size_t)(seconds * 44100.0);
  size_t done = 0, ph = 0;
  double renderSec = 0, worstBlock = 0, worstLater = 0;   // worstLater: after the first second
  size_t laterBlocks = 0, over50 = 0, over100 = 0;          // after the first second: blocks above 50 / 100 % of their time
  std::set<std::pair<uint32_t, uint32_t>> warmPairs; std::set<uint32_t> warmModes;
  for (const auto& t : dsp56k::g_jitTraceLog) { warmPairs.insert({t.pc, t.mode}); warmModes.insert(t.mode); }
  printf("WARM compiles %zu modes %zu:", dsp56k::g_jitTraceLog.size(), warmModes.size()); for (auto m : warmModes) printf(" %08x", m); printf("\n");
  for (const auto& p : warmPairs) if (p.first == 0x44 || (p.first >= 0xa3e && p.first <= 0xa52)) printf("WARMPAIR pc %06x mode %08x\n", p.first, p.second);
  dsp56k::g_jitTraceLog.clear();
  while (done < frames) {
    const size_t n = std::min(block, frames - done);
    for (size_t i = 0; i < n; ++i) in[i] = (int32_t)(0.1 * 8388607.0 * std::sin(2 * M_PI * toneHz * (double)(ph++) / 44100.0));
    if (switchRig && *switchRig && done >= nextSwitch) {
      std::vector<std::string> list; { std::string all = switchRig, one; for (char c : all + "|") if (c == '|') { if (!one.empty()) list.push_back(one); one.clear(); } else one += c; }
      list.push_back(rigA);
      e.SelectRig(list[switchCount % list.size()]);
      e.Idle(0);
      ++switchCount;
      if (switchCount > 1) printf("  change %zu: worst block %.0f %% at +%zu frames, JIT blocks made %llu (%llu in that block)\n", switchCount - 1,
                                  100.0 * curWorst, curWorstAt, (unsigned long long)curBlocks, (unsigned long long)curWorstBlocks);
      curWorst = 0; curWorstAt = 0; curBlocks = 0; curWorstBlocks = 0; changeAt = done;
      static const size_t every = [] { const char* e = std::getenv("KERNAMP_SWITCHEVERY"); return e && *e ? (size_t)atol(e) : (size_t)2 * 44100; }();
      nextSwitch += every;
      switchUntil = done + 44100 / 2;
    }
    const auto b0 = clk::now();
    KemperCore* core = e.BeginBlock(true);
    if (core && switchRig && *switchRig) e.DrainWrites(*core);   // the ring carries the rig change (as in the plug-in)
    const unsigned long long jb0 = core ? core->jitBlocksCreated() : 0;
    if (core) core->renderBlock(in.data(), l.data(), r.data(), n);
    for (const auto& t : dsp56k::g_jitTraceLog)
      printf("JITNEW change %zu at +%zu pc %06x words %u mode %08x us %.1f seen %d reused %d\n", switchCount, done - changeAt, t.pc, t.len, t.mode, t.ns / 1000.0, t.seenBefore, t.reused);
    dsp56k::g_jitTraceLog.clear();
    const unsigned long long jbn = core ? core->jitBlocksCreated() - jb0 : 0;
    if (core && tunerProbe) e.AfterRender(*core);
    e.EndBlock();
    if (tunerProbe && (done / n) % 8 == 0) e.Idle(0);
    if (raw) for (size_t i = 0; i < n; ++i) { const int32_t lr[2] = {l[i], r[i]}; fwrite(lr, sizeof lr, 1, raw); }
    const double dt = std::chrono::duration<double>(clk::now() - b0).count();
    renderSec += dt;
    worstBlock = std::max(worstBlock, dt / ((double)n / 44100.0));
    if (done >= 44100) {
      const double load = dt / ((double)n / 44100.0);
      worstLater = std::max(worstLater, load);
      ++laterBlocks;
      over50 += load > 0.5;
      over100 += load > 1.0;   // a dropout on a real-time thread
      if (load > 1.0) overFrames.push_back(done);
    }
    if (done < switchUntil) {
      const double load = dt / ((double)n / 44100.0);
      switchWorst = std::max(switchWorst, load);
      curBlocks += jbn;
      if (load > curWorst) { curWorst = load; curWorstAt = done - changeAt; curWorstBlocks = jbn; }
      switchOver += load > 1.0;
    }
    done += n;
  }
  if (raw) fclose(raw);
  if (tunerProbe) {
    e.Idle(0);
    for (int id = 16318; id <= 16334; ++id) printf("param %d %s\n", id, e.ParamPath(id).c_str());
    for (const auto& kv : e.DspReports())
      printf("dsp report %5d %-44s n %5d first %5d last %5d min %5d max %5d\n", kv.first, e.ParamPath(kv.first).c_str(), kv.second.count,
             kv.second.first, kv.second.last, kv.second.lo, kv.second.hi);
  }
  if (const char* sn = std::getenv("KERNAMP_STORENEW"); sn && *sn == '1') {   // round B: STORE as a new rig (old-format conversion)
    e.Idle(0);
    std::string path;
    const bool ok = e.StoreRig(true, &path);
    printf("store as new: %s %s\n", ok ? "ok" : "FAILED", ok ? path.c_str() : e.Error().c_str());
  }
  const DspInfo d = e.GetDspInfo();
  printf("warm-up %.2f s; %.1f s of audio in %.2f s: %.2fx real time (DSP load %.0f %%, worst block %.0f %%, after 1 s %.0f %%)\n",
         warm, seconds, renderSec, seconds / renderSec, 100.0 * renderSec / seconds, 100.0 * worstBlock, 100.0 * worstLater);
  if (switchRig && *switchRig)
    printf("rig changes %zu (live %u): worst block in the 0.5 s after a change %.0f %%, %zu blocks above 100 %%\n", switchCount,
           e.LiveRigChanges(), 100.0 * switchWorst, switchOver);
  printf("after 1 s: %zu blocks, %zu above 50 %%, %zu above 100 %% (dropouts)\n", laterBlocks, over50, over100);
  if (!overFrames.empty()) {
    printf("blocks above 100 %% start at frame:");
    for (size_t f : overFrames) printf(" %zu", f);
    printf("\n");
  }
  printf("emulated %.0f MIPS, %llu idle-loop skips, frames %llu, rig loaded at %llu\n", d.mips, (unsigned long long)d.spinSkips,
         (unsigned long long)d.frames, (unsigned long long)d.rigLoadedFrame);
  if (KemperCore* c = e.BeginBlock(true)) {   // measurement: loop passes per frame and the PCs they end at (KERNAMP_PCHIST=1)
    const double fr = (double)(c->frameCount() - frame0);
    printf("renderBlock passes %.1f per frame (frame-sync spin without its JIT block %.1f)\n", fr > 0 ? (double)c->loopPasses() / fr : 0.0,
           fr > 0 ? (double)c->nativeSpinPasses() / fr : 0.0);
    const KemperClockInfo ck = c->clockInfo();
    printf("DSP clock: PCTL $%06X, reference %.3f MHz, %.2f MHz, slot every %u %s\n", ck.pctl, ck.extalHz / 1e6, ck.speedHz / 1e6,
           ck.slotPeriod, ck.cycles ? "cycles" : "instructions");
    printf("JIT blocks recompiled for rewritten shared-RAM code: %llu (jitAfterFrame %d)\n", (unsigned long long)c->staleCodeRecompiles(),
           RackEngine::GetDspConfig().jitAfterFrame);
    const auto h = c->pcHistogram();
    uint64_t tot = 0; for (const auto& kv : h) tot += kv.second;
    for (size_t i = 0; i < h.size() && i < 16; ++i) printf("  pc %06x  %5.1f %%  %.2f per frame\n", h[i].first, 100.0 * h[i].second / (double)tot, h[i].second / fr);
#ifdef KERNAMP_PERIPH_STATS
    static const char* const kSrc[6] = {"ESAI clock", "DAX", "HDI08", "timers", "DMA", "callback"};
    for (int i = 0; i < 6; ++i)
      if (dsp56k::g_periphMinSource[i])
        printf("  next event from %-10s %.2f per frame, mean delay %.1f instructions\n", kSrc[i], dsp56k::g_periphMinSource[i] / fr,
               (double)dsp56k::g_periphDelaySum[i] / (double)dsp56k::g_periphMinSource[i]);
    {
      const auto* k = dsp56k::g_skipStats;
      printf("  JIT frame-sync skip: %.2f calls per frame (not allowed %.2f, SHI pending %.2f, step 0 %.2f, step 1 %.2f), mean step %.1f\n",
             k[0] / fr, k[1] / fr, k[2] / fr, k[3] / fr, k[4] / fr, k[0] ? (double)k[5] / (double)(k[0] - k[1] - k[2]) : 0.0);
    }
#endif
    // KERNAMP_DISASM=<hex lo>-<hex hi>: the program around the hot spots (measurement only)
    if (const char* dz = std::getenv("KERNAMP_DISASM")) {
      unsigned lo = 0, hi = 0;
      if (std::sscanf(dz, "%x-%x", &lo, &hi) == 2) {
        static dsp56k::Opcodes ops;
        dsp56k::Disassembler dis(ops);
        for (unsigned a = lo; a <= hi;) {
          std::string txt;
          const uint32_t len = dis.disassemble(txt, c->readMemory('P', a), c->readMemory('P', a + 1), 0, 0, a);
          printf("  P:%05x  %s\n", a, txt.c_str());
          a += len ? len : 1;
        }
      }
    }
  }
  e.EndBlock();
  return 0;
}
