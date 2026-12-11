// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// jit_vs_interp <segDir> <rig.stream> [frames=12000] [chunk=16] [jitAfterFrame=2]: runs two engines side by side on the
// same input -- one interpreter only (the reference), one with the JIT from `jitAfterFrame` -- and after every `chunk`
// frames compares their memory (P, X, Y below the shared RAM, and the shared RAM from $030000 to $060000). Prints the
// first chunks whose memory differs, with the differing words, and where the output first differs. For finding why the
// JIT drifts from the interpreter during the boot (2026-12-11, round A: the JIT used to wait until frame 8000).
// BYOF: the segment files and the rig stream are the user's own (see AGENTS.md); nothing here contains firmware data.
#include "KemperCore.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

std::vector<uint8_t> readFile(const char* p) {
  std::ifstream f(p, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

KemperCoreConfig makeConfig(const char* segDir, int jitAfterFrame) {
  KemperCoreConfig cfg;   // as examples/render.cpp
  cfg.segDir = segDir;
  cfg.entry = 0x802;
  cfg.spinSkip = {0x893};
  cfg.instrPerFrame = 44000;
  cfg.jitAfterFrame = jitAfterFrame;
  return cfg;
}

struct Range { char area; uint32_t lo, hi; };

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: jit_vs_interp <segDir> <rig.stream> [frames=12000] [chunk=16] [jitAfterFrame=2]\n");
    return 2;
  }
  const size_t frames = argc > 3 ? (size_t)atol(argv[3]) : 12000;
  const size_t chunk = argc > 4 ? (size_t)atol(argv[4]) : 16;
  const int jitAfter = argc > 5 ? atoi(argv[5]) : 2;
  const auto rig = readFile(argv[2]);
  if (rig.empty()) { fprintf(stderr, "no rig stream: %s\n", argv[2]); return 1; }

  KemperCore a(makeConfig(argv[1], -1)), b(makeConfig(argv[1], jitAfter));
  if (!a.boot() || !b.boot()) { fprintf(stderr, "boot failed\n"); return 1; }
  a.loadRig(rig.data(), rig.size());
  b.loadRig(rig.data(), rig.size());

  const Range ranges[] = {{'P', 0, 0x30000}, {'X', 0, 0x30000}, {'Y', 0, 0x30000}, {'P', 0x30000, 0x60000}};
  std::vector<int32_t> in(chunk * 4 + 4096), la(chunk), ra(chunk), lb(chunk), rb(chunk);
  size_t ph = 0, firstOut = (size_t)-1;
  int reported = 0;
  std::vector<uint32_t> pDiffsSeen;   // P addresses already listed
  for (size_t done = 0; done < frames; done += chunk) {
    for (size_t i = 0; i < in.size(); ++i)
      in[i] = (int32_t)(0.1 * 8388607.0 * std::sin(2 * M_PI * 110.0 * (double)(ph + i) / 44100.0));
    ph += chunk;
    a.renderBlock(in.data(), la.data(), ra.data(), chunk);
    b.renderBlock(in.data(), lb.data(), rb.data(), chunk);
    for (size_t i = 0; i < chunk && firstOut == (size_t)-1; ++i)
      if (la[i] != lb[i] || ra[i] != rb[i]) firstOut = done + i;

    size_t nDiff = 0, nP = 0;
    std::string list;
    for (const auto& r : ranges)
      for (uint32_t ad = r.lo; ad < r.hi; ++ad) {
        const uint32_t va = a.readMemory(r.area, ad), vb = b.readMemory(r.area, ad);
        if (va == vb) continue;
        ++nDiff;
        if (r.area == 'P') {
          ++nP;
          bool seen = false;
          for (uint32_t s : pDiffsSeen) if (s == ad) { seen = true; break; }
          if (!seen && pDiffsSeen.size() < 64) {
            pDiffsSeen.push_back(ad);
            char t[96];
            snprintf(t, sizeof t, "  P:%05x interp %06x jit %06x (frame %zu)\n", ad, va, vb, done + chunk);
            list += t;
          }
        } else if (reported < 3 && nDiff <= 24) {
          char t[64];
          snprintf(t, sizeof t, " %c:%05x %06x/%06x", r.area, ad, va, vb);
          list += t;
        }
      }
    if (nDiff && (reported < 3 || nP)) {
      printf("frame %zu: %zu words differ (%zu in P); instructions interp %llu jit %llu; pc %06x / %06x\n%s%s",
             done + chunk, nDiff, nP, (unsigned long long)a.instructionCounter(), (unsigned long long)b.instructionCounter(),
             a.getPC(), b.getPC(), list.c_str(), list.empty() || list.back() == '\n' ? "" : "\n");
      ++reported;
    }
    if (reported >= 3 && nP == 0 && done > 0 && pDiffsSeen.size() >= 64) break;
  }
  printf("first output difference at frame %s; P words that ever differed: %zu; JIT recompiles for rewritten shared RAM: %llu\n",
         firstOut == (size_t)-1 ? "none" : std::to_string(firstOut).c_str(), pDiffsSeen.size(),
         (unsigned long long)b.staleCodeRecompiles());
  return 0;
}
