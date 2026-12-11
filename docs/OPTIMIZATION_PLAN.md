# KernAmp optimisation and interface plan (2026-12-11)

Follows docs/REVIEW_PLAN.md step 3 and the DCI playbook rules it adopts (dci-core PLUGIN_REVIEW_PLAYBOOK.md):
every change is measured (callgrind instruction counts on the same render, before and after), nulled (bit-identical
output on the identity-gate rig set), and kept only if it gains. A change that does not gain is reverted and logged
under "Not taken". Firmware never goes to GitHub: every run below happens on a machine that has the owner's kaos.bin.

Owner goal (2026-12-11): 10-15 % off total CPU if realistic, from small wins that add up; a more efficient plug-in
interface for software use. The 10-15 % figure is unmeasured; the profile below says where it could come from.

## Where the CPU goes (author's profile, 2026-11-20, after the DO-loop fix)
| Share | Where | Status |
|---|---|---|
| ~25 % | Cabinet FIR loop (P:$2CD8, 510 taps per output sample) | already in registers; an exact-integer kernel is the next step |
| ~17 % | `KemperCore::renderBlock` loop itself | per-block checks: first change below |
| ~15 % | Peripheral emulation (ESAI clock, interrupts) | in the vendored engine; second phase |

## Results 2026-12-11 (M1 Max, owner's 14.2.2 MK2 firmware already on the Mac, Command Line Tools build)
The PC was not reachable with the firmware, but the M1 already had it (`~/Library/Application Support/KernAmp/Firmware/
14.2.2`), and its command-line compiler works without the Xcode licence (`DEVELOPER_DIR=/Library/Developer/
CommandLineTools`, Unix Makefiles, Release, arm64). Nothing left the Mac but timings and MD5s. `dsp_bench`, 10 s, block
512, best of 3, four rigs (Pea V 6505 #2, Value Crunch #1, Sold S+L+O crunch, High Watt crunchy); out.raw MD5 identical to
55539bb on all four after every step kept:

| Step | 6505 #2 | Value Crunch #1 | Sold S+L+O | High Watt |
|---|---|---|---|---|
| 55539bb | 5.41x | 4.77x | 5.34x | 5.26x |
| renderBlock bisect-switch hoist (947d7d6) | 5.37x | 4.79x | 5.37x | 5.20x |
| + FIR MAC kernel on (841e84a) | 6.39x | 5.65x | 6.37x | 6.31x |
| + JIT spin skip full step, renderBlock fast path (e5c0888) | **7.01x** | **6.23x** | **6.97x** | **6.82x** |
| round C start (release/2026-12-11 after round B, same M1, other day load) | 6.97x | 6.11x | 6.74x | 6.55x |
| + idle timers ask for no peripheral updates (round C) | 7.57x | 6.64x | 7.60x | 7.39x |
| + frame-sync spin pass without its JIT block (round C) | 7.48x | 6.50x | 7.40x | 7.22x |

Round C (2026-12-11): the last two rows are separate runs (the spin pass measured as an interleaved A/B in one run: +0.7-1.0 %
on all four rigs, `KERNAMP_NATIVESPIN=0` for the comparison); run-to-run spread on the M1 is about 1-2 %. MD5s unchanged
throughout. renderBlock passes per frame 77.8 -> 64.8 (6505 #2); peripheral events per frame 16 -> 8 (only the ESAI slots).
Rig changes at small buffers, the DSP thread option and what did not help: AGENTS.md "Round C" and docs/ROUNDS.md.

+30 % real-time headroom per instance, bit-identical. Kept and on by default: the FIR kernel (`jitMacKernel`), the full-step
spin skip (`jitSkipFullStep`), the renderBlock fast path (`KERNAMP_NOFASTLOOP=1` for A/B).
Plug-in side (declared changes, x86_64 measurements, tests pass): host-rate resampler 2.2x faster (48 kHz path: silent
Return / Send channels skipped exactly, four partial sums; `resampler_test` 24/24); IR cabinet convolver ~4x faster (two
partition sizes 128 / 2048, split spectra, vectorized direct part; `ir_convolver_test` passes; 1 s stereo IR 9 % -> ~2.5 %
of a core).
Not taken (measured, no gain, reverted): skipping the TFS-set half of the frame-sync wait in renderBlock (P:$891; the JIT's
own skip already stops at the event: same 150 passes per frame); an IPR-field lookup table in isInterruptMasked (noise).
Measured facts for the next round (post-load, 6505 #2): ~78 renderBlock passes per frame, 24 of them at the frame-sync
spin P:$893 (one per peripheral event / interrupt), 7 at the input stage DO loop P:$4F2E; peripheral events 16 per frame
(8 ESAI slots, 8 timer). Line profile after the fast path: FIR kernel ~8 %, ESAI clock / execTX / execRX ~10 %, interrupt
dispatch ~5 %, mode-change check ~2 %, the rest JIT code. Tools added: dsp_bench passes per frame + PC histogram
(`KERNAMP_PCHIST=1`), `KERNAMP_DISASM=lo-hi`, a `-DKERNAMP_PERIPH_STATS` build (next-event source, spin-skip stats).

## Done here, without firmware (nothing sent to the Mac or the PC)
1. Engine unit tests (`dsp56kTestRunner`, Linux x86-64, Release): baseline passes (10.8 s).
2. `renderBlock`: the JITINTERP / JITFIXDO bisect-switch checks are decided once per call. When neither switch is set
   (always, in the plug-in) the JIT branch no longer reads the program counter or tests two ranges on every block.
   Branch `perf/render-block-jit-dispatch`. Equivalent by construction (both conditions are false when the switches are
   unset; the config is read only in the constructor). `kempercore` compiles; unit tests unaffected (engine untouched).
   **Not yet measured and not yet nulled**: needs the owner's firmware.

## To run on the PC (callgrind) and the M5 (timing), once the owner says go
Baseline first, on the commit before the change, then the same on the branch:
- `dsp56kTestRunner`, `resampler_test`, `rm_net_test` (no firmware).
- `dsp_bench` and `multi_e2e` with the owner's segment files and rigs: 6505 #2, init, ENGL Morse Lead, SLO100,
  a 14.2.1 Crunch; 44.1 / 48 / 96 kHz. Output hashes must match (identity gate: bit-identical, or a declared change).
- callgrind instruction count of the same render, before and after, per function (`callgrind_annotate --tree=caller`).
- Keep the change only if the count drops. Log it either way in the CHANGELOG with the numbers.

## Next measured candidates (in order of expected worth)
1. **Cabinet FIR kernel** (about 25 %): exact integer multiply-accumulate with an overflow guard, falling back to the
   current loop. Numerical / audio-thread work: CHAT_PROTOCOL section 5 puts it on a stronger model (Opus or Fable).
   **Status 2026-12-11:** code on branch `perf/cabinet-fir-kernel` (commit 9fb8f54), `JitConfig::doLoopMacKernel`, off by
   default (`KemperCoreConfig::jitMacKernel`; `KERNAMP_MACKERNEL=1` turns it on for a measurement). Unit-tested: the new
   `doLoopMacKernelEquivalence` (kernel on vs off, whole state identical, 15 cases) passes on Linux x86_64; CI runs it on
   macOS arm64 / x86_64 and Windows. Still for the PC / M5: the identity gate above with the switch off vs on (same rigs and
   rates), callgrind before / after per function; turn the default on only if bit-identical and the count drops.
2. **Remaining `renderBlock` checks** (about 17 %): the SPINSKIP PC scan, the `shiRxCount` reads (up to three per
   pass), the post-exec hook test. Each one separately measured; the order of the reads must not change behaviour.
3. ~~**JIT invalidation on X/Y writes into compiled code**~~ (REVIEW_PLAN 3c) -- done 2026-12-11 (round A): `guardBridgedCode`,
   bit-identical, no measurable cost. `jitAfterFrame = 8000` stays for another reason (DO-loop time model during the boot, see
   AGENTS.md); the 6505 #2 rig-load residue no longer exists.
4. **Peripheral emulation** (about 15 %): ESAI clock and interrupt paths in `engine/dsp56300`. Round C took the idle timers'
   half of the events; left: EsxiClock::exec / Esai::execTX / execRX / isInterruptMasked (~8 % together in the M1 profile).
5. **Plug-in side**: `UpdateStatusText` rebuilds its string every idle tick (small allocations, not a real cost);
   cache it only if a profile shows it.
Already cheap, nothing to take: the lock-free rings between the interface and the audio thread; redraws happen only
on change.

## Interface for software (proposals for the owner; nothing built)
The Rack layout mirrors a hardware unit: select a module, then turn a shared knob. Software can do the same job directly.
- **Search first**: one search box over rigs, amps and cabinets, with Recent and Favourites on top (the library view
  already goes this way).
- **Direct editing**: click or type a value on any control; no select-then-turn step.
- **One screen**: the signal chain and the selected module's controls visible together.
- **Chain by drag**: reorder, bypass and swap modules by dragging.
- **Compare and undo**: a visible before / after toggle and an undo history.
The DCI DESIGN_GUIDE.md covers DCI and TUS plug-ins; KernAmp is a fork that is contributed back upstream, so the guide
is a reference here, not a rule.

## Hand-off (2026-12-11, 8:12 AM ET)
9:5x AM: the FIR kernel is on `perf/cabinet-fir-kernel` (off by default, unit-tested); next is its identity gate and callgrind run on the PC / M5.
Done (pushed): branch `perf/render-block-jit-dispatch` (the one `renderBlock` change, unmeasured) and this plan; branch
`smoke/hosted-mac-55539bb` (a hosted-Mac smoke test of the 55539bb artifact: bundle universal, signature valid, app starts;
it can be deleted). Build 55539bb itself is untouched on `feature/library-view-ir-cabinet`; no tag was pushed.
Open: (1) install + click-test of 55539bb on the owner's M1 is waiting for the owner (the M1 is busy with installs today;
`gh auth login` on it would let a mac-run job fetch the artifact; menus, rigs, lights and IR drop need a real session);
(2) the `renderBlock` change needs callgrind + the identity gate with the owner's firmware (PC / M5) before it is kept;
(3) the software-interface proposals above are on the DCI Design Hub, "Waiting for approval" page, board
`KernAmpSoftwareUi` (posted 2026-12-11 ~8:45 AM ET; six yes / no questions: search, click-and-type, one screen as a
second view, drag slots, A/B + history, look). Nothing is built until the owner answers.
Next, in order: (a) done (board posted); (b) cabinet FIR kernel (stronger model); (c) remaining
`renderBlock` checks, one measured change each; (d) the Mac install and click-test when the owner says the M1 is free.
