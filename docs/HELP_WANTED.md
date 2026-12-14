# Help wanted

Work on KernAmp that is open for anyone to take on. Nobody on this fork is working on these. If you start one, say so
(an issue or a pull request comment) so work isn't done twice. Pull requests go to this fork's `release/2026-12-11` branch
or, better, straight to the original project, [HYP0x08/KernAmp](https://github.com/HYP0x08/KernAmp).
Read `AGENTS.md` first: no firmware, rigs or audio in the repo, no `-ffast-math`, and every change to the signal path says
how it was verified (the identity gate below is the standard check).

**Identity gate** (for engine changes): `dsp_bench <segDir> <fwDir> <rig.kipr> 10 512 out.raw`, best of 3, on your own
firmware import (14.2.2): the MD5 of `out.raw` must not change for any rig you test. A change that alters the sound must
say so, be measured, and ship as an option that is off by default.

## 1. Windows: build and test on a real Windows PC
The Windows x64 VST3 is built in CI and cross-built with clang-cl, but has never been loaded on real Windows.
To check: the plug-in loads and plays in a host (Reaper, Cubase, Studio One, FL Studio); several instances while the host
plays and the UI stays clickable (`IGRAPHICS_DISABLE_VSYNC` fix, see AGENTS.md "Windows: multiple instances..."); window
moves without the buttons jumping; the docked Rig Manager grows the window; drag and drop from Explorer (.wav IRs, rigs);
Rig Manager Link (UDP 5727 next to Kemper Rig Manager on the same PC, firewall prompt, VPN adapters); rig names with
non-ANSI characters; the DSP thread option; latency compensation in the host. `docs/CHECKLIST.md` is the hand-check list.

## 2. Linux version
The engine and every no-firmware test build and pass on Linux (x86-64 and aarch64). The plug-in shell does not: iPlug2's
Linux support is not in its stable release and our window code is macOS / Windows specific. Options, cheapest first:
evaluate iPlug2's Linux (X11) branch for VST3 + the App; a headless command-line renderer for batch use; porting the shell
to a framework with solid Linux support (large).

## 3. Maintenance
- **Firmware version table.** Several constants are tied to OS 14.2.1 / 14.2.2: the frame-sync spin address (`spinSkip`
  P:$893), the display-text offsets in `profiler.bin` (`ArmDisplay`), the boot-loader offsets. A new Kemper OS would
  break them quietly. Wanted: one table keyed by the firmware version read at import, a clear message for an unknown
  version, and a way to add a version without code spread over several files.
- **Resync with upstream dsp56300.** The vendored engine was last merged with upstream at 8b731966. Upstream keeps fixing
  CCR / AGU / DO-loop details, checked against Motorola's sim56300. A three-way merge, then the unit tests and the identity
  gate; the fork's own changes are listed in AGENTS.md.
- **A firmware-free regression test.** CI cannot use firmware. A small synthetic DSP56300 program covering the loop shapes
  the firmware uses (single-instruction DO loops, the FIR MAC loop, frame-sync waits, interrupts, bridged-RAM code
  writes), run JIT vs interpreter in CI, would catch JIT regressions on every push.

## 4. CPU spike on the first live rig change at very small buffers
At a 32-frame host buffer, the one audio block in which a live rig change runs firmware code not yet compiled by the JIT
(the first change to a given rig, or code the change rewrote) takes about 100 % of the block's budget; 64 frames and up stay
under about 73 %. Already done: blocks compiled in the second after a change skip the JIT optimizer
(`jitLightCompileOnRigChange`: 149-159 % down to 95-103 %, output bit-identical). Tried without gain: a warm-up rig change
at boot (changes the output), capping block length. Next step: cache compiled blocks by the code they hold, so code
rewritten back to something already seen reuses its block; JIT blocks link to each other, so this is a larger engine change.
Measure with `KERNAMP_BENCHSWITCH=<rig2>` in `dsp_bench` (a change every 2 s, worst block in the 0.5 s after each).
Also reported on the original project (HYP0x08/KernAmp pull request #3).

## 5. Comparison with a real Kemper Profiler
Nobody has compared KernAmp's output with the hardware. Wanted, from someone with a Profiler (MK1 or MK2) on OS 14.2.x:
the same rigs and the same DI recording through both, level-matched, with the difference measured (null depth, spectrum);
and Classic Profiling of a real amp through KernAmp's Send / Return (PROFILER mode: right output = Send, right input =
Return), including whether the HAL gain requests (NRPN 16320-16325, logged but not acted on) matter on real gear.
