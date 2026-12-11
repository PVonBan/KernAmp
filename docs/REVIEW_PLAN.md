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

## Adopted from the DCI playbooks (2026-12-11; dci-core AMP_/PLUGIN_REVIEW_PLAYBOOK.md)
Not adopted: SPICE noise / THD-vs-netlist (no netlist, the firmware is the circuit), the audio battery (it compares two
builds of a circuit plug-in; here a deterministic hash does it better), AU / auval (KernAmp is VST3 + App).
1. **Every new check is proven to catch the fault**: run it against the old code and show it fails (NaN, reset, IR swap).
   Audit the existing tests for ones that cannot fail (mutate the code under test, see it go red): `rig_files_test`,
   `kipr_compose_test`, `rig_library_test`, `ir_convolver_test`.
2. **Identity gate**: render a fixed rig set (6505 #2, init, ENGL Morse Lead, SLO100, a 14.2.1 Crunch) and hash the
   output before and after every engine / host-path change; "bit-identical", "rounding level" or "declared change".
   Hashes stay on the owner's machines (they come from firmware output); never in the repo.
3. **Extremes scene** (stability): full-scale squares, 0 dBFS DI, silence, DC step, NaN / inf / denormal input, at
   44.1 / 48 / 88.2 / 96 / 192 kHz and block sizes 1, 37, 64, 512, 4096; output finite, no hang (forked child +
   `alarm()`), and the same on x86_64 (Rosetta) and arm64 (the NaN finding is exactly the NEON-vs-x86 case).
4. **Block-size null**: the same input at host blocks 1 / 37 / 64 / 512 must give identical output (fixed waits, not
   variable ones, so the warm-up thread's timing cannot differ between runs); report the lag in every null.
5. **Worst block, not the average**: `dsp_bench` gets a per-block deadline column (known: 1.1 ms vs 0.73 ms budget at a
   32-frame buffer), measured while rigs change, knobs move, the IR is swapped and the host rate changes.
6. **Every switch flipped mid-note** has no step and no peak, the click window as long as the whole switch: IR load /
   clear, Kemper cabinet on / off, rig change, Live on / off, bypass both ways (engage must crossfade too).
7. **Host behaviour**: pluginval (strictness 10, as the PC round does) on the VST3 once the engine is ready; reset /
   stop / locate / offline bounce; a rate change mid-play (rebuilds the host-rate bridge and the IR); latency reported
   = heard (finding 3).
8. **Pre-merge "assume bugs were missed"**: two independent reviewers given only the diff, one on correctness /
   stability (threads: `mIrPending` / `mIrRetired`, config, file operations), one on performance; then re-scan every
   fix's diff. Priority: the library view and IR code, which has never been compiled in the plug-in.
9. **Decisions** go in `docs/DECISIONS.md` (number, decision, numbers, effect on the sound, how to reverse); the final
   report carries them as a table. Rollback branch before the first change.
10. Firmware runs only on the owner's machines (xenon, M5): no self-hosted runner on this public repo.
