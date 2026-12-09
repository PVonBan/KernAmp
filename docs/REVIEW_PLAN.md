# KernAmp review plan (fork PVonBan/KernAmp, branch review/2026-12-09)

Adapted from the DCI plug-in review playbook. Truth = the interpreter (`-int`); there is no real-hardware reference.
Firmware (Profiler OS 14.2.2 update file) is never committed: it lives on the owner's machines only.

## Findings so far (read-only, 2026-12-09, nothing measured yet)
1. NaN input: `ToDsp24` casts a NaN to int (UB). x86-64 gives INT_MIN (full-scale negative), arm64 gives 0.
2. No `OnReset`: transport stop / locate / offline bounce does not clear the firmware's delay and reverb tails.
3. Latency not reported to the host (4.4 ms DSP, 2.9 ms Live, +2.35 ms resampler at 48 kHz).
4. JIT is not used for the first 8000 frames (`jitAfterFrame`); X/Y writes into compiled code are not tracked.
   Open: 6505 #2 differs from the interpreter by about -43 dB when the JIT is on during rig load.
5. Remaining CPU: cabinet FIR loop ~25%, `renderBlock` ~17%, peripheral emulation ~15% (author's profile, 2026-11-20).

## Steps
0. Baseline on the PC and the M5: `dsp56kTestRunner`, `resampler_test`, `rm_net_test`, then `dsp_bench` and `multi_e2e`
   with the owner's firmware (callgrind instruction counts on the PC; microseconds on the M5).
1. JIT vs interpreter null over every factory rig (bit-identical, or a masked residual), 44.1 / 48 / 96 kHz.
2. Stability fixes 1-3 above, each with a test that fails on the old code.
3. Measured optimisations, kept only if the callgrind count drops and the output is bit-identical:
   a. `renderBlock` per-block checks, b. FIR kernel (exact integer, overflow-guarded, falls back to the loop),
   c. JIT invalidation on X/Y writes into compiled code (then `jitAfterFrame` can go).
4. Install on the M5 / M1 for the owner's listen; no release tag without the owner's say-so.
