# KernAmp work rounds (owner decisions 2026-12-11, 1:16 PM and 1:24 PM ET)

Every round's chat:
- Runs unattended to the end: makes decisions instead of asking, reports them; fixes whatever blocks it (build, CI, tooling,
  machine set-up) instead of stopping; keeps going until every item on its list is done and tested.
- Works on its own branch from `release/2026-12-11` (after the previous round's merge for B and C), merges back into
  `release/2026-12-11` when its tests pass. No push to `master`, no tag, no release.
- Firmware is only on the M1 (`~/Library/Application Support/KernAmp/Firmware/14.2.2`): engine checks run there through
  dci-recorder8 `tools/mac-run.sh '<cmd>' main <min> dci-mac-studio`, built with the Command Line Tools (dci-core
  `skills/dci-shared-techniques/mac-building.md`, "Building an App on the M1 without the Xcode licence"). POLICY line:
  heavy runs on the M1 instead of the Xeon PC, because the PC has no firmware.
- Identity gate for engine changes: `dsp_bench` 10 s, block 512, best of 3, 4 rigs; out.raw MD5 must stay
  6505 #2 70e1e89c798f8d011eb919c58bae0e49, Value Crunch #1 c68298aef20e97f127663ea3623b6aac,
  Sold S+L+O crunch 53ffc8021be2ac2d6b406a6d7c91eafb, High Watt crunchy 4b1e38f2e4bc81253dc1a87d27863e95
  (template: the M1 job in docs/OPTIMIZATION_PLAN.md "Results 2026-12-11"). Speed work is kept only if bit-identical and faster.
- Listening: Claude cannot listen. A change that alters the sound is measured (level, spectrum, null depth against the
  reference) and, if the difference is above about -60 dB, ships as an option OFF by default; the owner listens once at
  the end of all rounds. Measurement never waits for the owner.
- At the end: install the App and VST3 on the M1 as new bundles (never in place), run the UI test driver
  (`vst/KernAmp/tests/uitest`), update AGENTS.md, write the hand-off below, report with ET times, CHAT / MODEL lines.

## Round A (Opus): correctness
1. Report the plug-in's latency to the host (DSP 193 frames at 44.1 kHz, 129 in Live mode, plus the host-rate resampler's
   delay at other rates; update when Live mode or the sample rate changes).
2. JIT: invalidate compiled blocks when X / Y writes land on bridged P addresses holding compiled code (the start-up
   linker at P:$19F2 and rig-load writes), so `jitAfterFrame = 8000` can go and the 6505 #2 JIT-vs-interpreter residue
   on rig load (about -43 dB) disappears. Prove JIT = interpreter bit for bit on the 4 rigs plus a 14.2.1 Crunch.

## Round B (Opus), after A: emulation fidelity and small gaps
1. DSP clock: find what PCTL / clock the ARM sets at run time (profiler.bin, "updated f_dsp" log string) and emulate it;
   measure the effect; option OFF by default if the sound changes.
2. Confirm the guessed behaviours from the ARM firmware (time box 2 h each, then decide and document): pedal links and
   the ResetVolumePedal threshold, effect buttons Toggle / Thru (Pedals::PedalMatrix), StompMuteTail on CC 26 / 28,
   discrete parameters switching at the Morph mid-point, DLY / REV type ranges 145-166 / 177-193, colours for types
   outside the 183-entry table. Fix the code where it was wrong.
3. Small gaps: send the fixed-effects block (640-680) and func 6 events if the ARM sends them; write the converted v3
   profile blobs back on STORE; the Live-mode output jump (firmware re-scheduling a block); keep the looper through
   engine rebuilds; the HAL gain requests during profiling (16324 ...) acted on; read the DSP's tuner result over SHI
   instead of the plug-in's own detector. Not in scope: the second DSP core, S/PDIF.

## Round C (Opus), after B: speed
1. Peripheral emulation (ESAI clock, execTX / execRX, interrupt dispatch, about 15 %).
2. Frame-sync waits: 24 stops per frame at P:$893; handle the spin inside the engine.
3. Rig change at small buffers: worst block within a 32-frame buffer's budget.
4. Each instance's DSP on its own thread (host parameter / setting, OFF by default, one buffer of added latency,
   reported to the host); measure series instances on one track before / after.

## Round D (Sonnet), parallel to A-C: interface
Right-click menus for Morph, effect buttons I-IIII (left click), SYSTEM / QUICK / INPUT / OUTPUT, the status bar;
hover tooltips; IR crossfade on switching and IR audition; undo for rig changes; rig drag between folders tested on a
scratch folder. Branch from `release/2026-12-11`, merge back at the end (merge origin first: rounds A-C may have landed).

## Round D2 (Sonnet), after D: Rig Manager docked under the rack, drag and drop onto the rack (owner, 2026-12-12 4:03 AM ET)
1. Docked library: the Rig Manager view below the rack panel in the same window (toggle: overlay / docked / hidden, saved
   in config.json); the window grows in height (host resize, `ConstrainEditorResize` without the fixed 1400:440 ratio
   when docked); the rack keeps its look and scale.
2. Drag from the library onto the rack: a rig onto the LCD rig name or BROWSE = load it; a rig onto the AMP key or the
   amp box in the LCD chain = use its amp only; onto CABINET = its cabinet only (`UseRigPart`); an IR (library list or
   Finder .wav) onto CABINET or the cab box = load the IR (in place, never copied); a rig onto a PERFORM slot = store it
   there. Drop targets light up while dragging; a drop on anything else does nothing.
3. Library sections (owner, 4:17 AM): Rigs / Amplifiers / Cabinets / Impulse Responses in the left tree. Amplifiers and
   Cabinets are gathered from the rigs in all library folders (the amp part and the cab part of each rig, as `ComposeRig`
   splits them), one entry per distinct profile (same blob = one entry, "Used in: n rigs"); columns name / manufacturer /
   model / gain / used in / profiled by from the rig strings; filters Clean / Crunch / High Gain / Bass; "By manufacturer" /
   "By speaker" groups. Dragging an amp onto AMPLIFIER (or the amp box on the display), double-click or right-click "Use"
   swaps only the amp (stomps, cabinet, EQ, effects stay; unsaved rig); cabinets the same onto CABINET. Arrow keys audition
   amps / cabinets on the current rig, like the IR list. Board: Hub "Waiting for approval", KernAmpDocked (6 questions).
4. Tests: `rack_ui_test` drop-target hit tests, a library test for the amp / cab gathering and de-duplication (no firmware); UI test driver steps for each drop (`drag` from a library row to a rack
   point) with dumps; install on the M1; update the owner checklist in docs/CHECKLIST.md.
   Build what the board's answers approve; anything answered no is left out.
   Owner answers 2026-12-12 4:18 AM: (1) docked library with the Overlay / Docked / Hidden switch: yes; (2) Docked is the
   default for new instances: yes; (3) the drop targets in item 2: yes; (4) an IR dropped on AMPLIFIER (or the amp box)
   loads as the cabinet IR, the same as on CABINET ("probably dragged to the wrong spot by mistake"). 4:19 AM: (5) the
   Amplifiers / Cabinets sections (item 3): yes; (6) arrow keys audition amps / cabinets on the current rig: yes. All of
   round D2 is approved: build items 1-4.

## Round D3 (Sonnet), after D2: Signal Chain tab in the dock (owner approved 2026-12-12 6:06 AM, Hub board KernAmpChain)
1. The dock's top row is the shared DCI bar (dci-core DESIGN_GUIDE.md "Layout and hierarchy" 1 and board UI1): fold, undo /
   redo | previous / rig name (number, `*` when edited) / next, favourite, library, centred | A/B, readout, OUT, Save, menu,
   zoom as one menu (compact form, so the rig group stays centred), bypass. The bottom bar's Size... goes (zoom lives here).
   Family tokens and type: Barlow, dark base, 13 pt letter-spaced group titles, 4-point grid, KernAmp accent blue.
2. Tabs Library | Signal Chain under the bar; Overlay / Docked / Hidden on the right of the tab row.
3. Chain strip in signal order, three sections set apart by space and their own tint: Stomps A-D (cool blue), Stack AMP / EQ
   / CAB (warm), Effects X / MOD / DLY / REV (green), arrows between. Chips: effect-type colour bar, slot name, an on / off
   switch (position + colour), name on up to two lines; empty slots dashed "+ Add". Selected chip: accent outline and a
   pointer to its editor; the editor takes the section's tint.
4. Left column follows the selected chip: Effects browser (categories in firmware colours, search) for stomp / effect slots,
   Amplifiers for AMP, Cabinets for CAB (gathered as in D2). Click or arrow keys try one on this rig, Enter keeps, Esc goes
   back; drag onto a chip works (accepting chips light up; DLY / REV take only their types); drag a chip out empties it;
   chip onto chip swaps; one UNDO step each.
5. Editor: every parameter of the slot on one page (from the firmware's definitions), knobs per the guide's control rules
   (label above, arc from origin / centre for bipolar, value box below, double-click reset, right-click type a value).
   Stomp / effect header: type menu, On, Copy, Paste, Reset to rig, Save preset... (own effect presets in a folder next to
   the rigs, listed in the browser). Amp header: "AMP IN THIS RIG" menu, On, Reset, Save amp..., ⋯ (Copy / Paste). Cabinet
   header: Kemper cabinet / IR file switch, "CAB IN THIS RIG" menu, On, Reset, Save cab..., ⋯; then Volume, High Shift,
   Low Shift, Character, the cabinet's details from the rig, Pure Cabinet, drop a .wav for an IR (in place, not copied).
6. Rack stomp keys (and Edit... in their menus) select the slot in this tab when the dock is open.
7. Tests and delivery as D2: rack_ui_test / library tests for the new logic (no firmware), UI driver steps with dumps,
   identity gate unchanged, install on the M1, hand-off line, items added to docs/CHECKLIST.md.

## Later work (owner decisions 2026-12-12 6:18 AM)
- KernAmp's heavy runs stay on the M1 (only it has the firmware); this is accepted, no POLICY line needed for it.
- Handed to anyone who wants them, in `docs/HELP_WANTED.md`: Windows build and test, the Linux version, maintenance
  (firmware version table, dsp56300 resync, firmware-free regression test), the rig-change CPU spike at 32-frame buffers
  (also reported upstream on HYP0x08/KernAmp #3), and the comparison with a real Kemper (we are not doing it).
- v0.2.0 published from this branch (owner 6:18 AM). Contribution PR 4 (click menus and approved UI) after the owner's
  hand check.

## Hand-off (each round appends one line: date, round, done, branch tip, open items)
- 2026-12-11, round A (Opus), 1:26-2:55 PM ET. Done: (1) latency reported to the host: 193 frames at 44.1 kHz, 129 in Live
  mode, scaled + resampler at other rates (48 kHz: 323 / 253), followed on the idle timer; `resampler_test` checks it at 5 rates
  (impulse within 1 frame), UI test `latency.txt` on the M1 app at 48 kHz: 323 -> 253 -> 323. (2) JIT: bridged-code guard
  (`JitConfig::guardBridgedCode`, on) + the interpreter's opcode cache reset on X / Y writes to bridged code; unit test
  `bridgedCodeWrittenThroughXY` (arm64 + x86-64). JIT = interpreter bit for bit on the 4 gate rigs + init.kipr (dsp_bench 10 s)
  and on the 14.2.1 crunch stream (kernamp_render, 8 slots); the 6505 #2 -43 dB residue was already gone. **`jitAfterFrame = 8000`
  stays**: the boot difference is the interpreter running long DO loops atomically (linker P:$19F2, loader P:$1F27) while the
  JIT services interrupts, not stale code (guard: 0 recompiles); JIT from frame 2 = -49 to -86 dB vs the interpreter. Identity
  gate MD5s unchanged. Installed on the M1 (App + VST3, new bundles, arm64, ad-hoc signed); UI walkthrough 74/74 steps.
  Branch tip: see `release/2026-12-11` (merged from `roundA/latency-jit`). Open: latency not yet checked in a real host's track
  alignment; `jit_vs_interp` tool added for any later boot-timing work; nothing for the owner's ears from this round.
- 2026-12-11, round D (Sonnet), 1:27-3:40 PM ET. Done: right-click / click menus (Morph, effect buttons I-IIII left click, SYSTEM / QUICK / INPUT / OUTPUT pages, status bar), hover tooltips, IR audition (the 20 ms IR crossfade on switching already existed and is unit-tested), undo / redo for rig changes (30 steps, unsaved edits come back), rig drag between folders tested on a scratch library (copy with Alt, move). Tests on the M1: rack_e2e 258 passed / 1 failed (CC 17 0, also fails on release before round D), unit tests all pass, identity gate MD5s unchanged, UI driver `round_d.txt` run on the installed App; owner config.json restored after the run. Installed on the M1 (App + VST3, new bundles, ad-hoc signed). Branch tip: `release/2026-12-11` 14049f7 (merged from `round-d/interface`, with round A merged in). Open: native pop-up menus and screenshots not checked (the M1 runner cannot); Morph held / toggle pick not exercised (no firmware rig has morph values); IR audition not heard; CC 17 0 failure to look at. New chat starter: repos: PVonBan/KernAmp branch release/2026-12-11, PVonBan/dci-core, PVonBan/dci-recorder8.
- 2026-12-11, round B (Opus), 2:57-5:40 PM ET. Done: (1) DSP clock: the ARM computes f_dsp on a 27 MHz reference; the firmware's
  own start-up code writes PCTL $09205A (245.7 MHz) to X:$FFFF7D, which the emulator never applied (below its peripheral range): it
  has run on the reset $2B60C2 (199.68 MHz, 2080 instructions per slot). Option `realDspClock` (config `dspClock`, DSP Info row):
  27 MHz + $09205A, 696 per slot (5571 per frame), no dropouts, ~5 % faster; sound changes (+1.1 dB, gain-matched null -51 dB at
  110 Hz, -23..-30 dB at 1 kHz) -> OFF by default, for the owner's listen. (2) From the firmware's PanelLogic: ResetVolumePedal
  threshold 25p = 4096 and value 4096 confirmed, range condition fixed to <= 8192; CC 26 / 28 now set StompMuteTail to the on / off
  value (was 1 before switching off). Time-boxed, unchanged: effect buttons Toggle / Thru (native PedalMatrix code), morph
  mid-point, colours past the table, DLY / REV type ranges. (3) STORE writes the DSP's v3 conversion of an old-format profile (old
  banks dropped, v3 blobs appended; unit-tested, no old-format rig on the M1 to run it); DSP reports read during the warm-up; a loop
  in the looper keeps the engine through a host deactivate / reactivate; tuner cents from the DSP's Global/Tuner/Tune (163.84 per
  cent, used while it agrees with the note detector). Decided, documented in AGENTS.md: HAL request 16324 (2 -> 3 during a
  measurement) recorded, not acted on (meaning not in the firmware data; profiling passes); fixed-effects block / func 6 still not
  sent; the Live-mode jump is the firmware's own re-render, nothing to fix on the plug-in side. Tests on the M1: identity gate MD5s
  unchanged (4 rigs), rack_e2e 262 passed / 1 failed (CC 17 0, fails on release before round B too), unit tests pass, profile_e2e
  all passed. Installed on the M1 (App + VST3, new bundles, arm64, ad-hoc signed); UI walkthrough 74/74, latency script run.
  Branch tip: `release/2026-12-11` (merged from `roundB/fidelity`). For the owner's ears: the DSP clock option (DSP Info > DSP
  clock). Open: the CC 17 rack_e2e failure; a real old-format rig for the v3 write-back; the DLY tail with CC 26 not measurable
  with that rig's delay defaults.
- 2026-12-11, round C (Opus), 5:46-6:55 PM ET. Done (M1, branch `roundC/speed`, identity-gate MD5s unchanged after every step):
  (1) peripheral emulation: idle timers no longer ask for updates every 2048 instructions (`Timers::setSkipWhenIdle`,
  `timersSkipIdle`, `KERNAMP_TIMERSKIP`): the firmware never enables a timer, and they were half of all peripheral events.
  6505 #2 6.97 -> 7.57x real time, Value Crunch 6.11 -> 6.64x, Sold S+L+O 6.74 -> 7.60x, High Watt 6.55 -> 7.39x (+9-13 %);
  loop passes per frame 77.8 -> 64.8. (2) frame-sync waits: stops at P:$893 24 -> 13 per frame (the timer change), and 12 of
  them now run in `renderBlock` without the JIT block (same steps, same order: `DSP::execInterruptFunc` / `execJitBlock`,
  `dspSkipToEsaiTransmitFrameSync`; `KERNAMP_NATIVESPIN=0`), bit-identical, +0.7-1.0 %. (3) rig change at small buffers:
  the fast loop also while rig bytes are fed, and blocks compiled in the second after a live change skip the JIT optimizer
  (`jitLightCompileOnRigChange`, `KERNAMP_LIGHTCHANGE`; output unchanged). 32-frame buffer, worst block after a change:
  149-159 % -> 95-103 % (6 of 8 changes ~60 %); 64 frames <= 73 %, 128 <= 56 %. **Not fully within budget**: the one audio
  block that compiles new firmware code (the first change to a rig, or code the change rewrote) still reaches ~100 % at 32
  frames. Tried without gain: a warm-up rig change (changes the output MD5), capping block length. Next step would be a JIT
  cache of compiled blocks by content (a larger engine change). (4) DSP thread per instance: host parameter "DSP Thread"
  (off by default, state version 6, status-bar menu), `DspPipeline.h`, one host buffer of added latency reported (UI test at
  48 kHz: 323 -> 835 -> 323, sound in all three). `series_bench` (6505 #2, 10 s): 4 / 6 / 8 instances in series at 512
  frames 1.6 / 1.06 / 0.84x real time -> 6.4 / 6.5 / 6.5x, no block over its time; each threaded output = direct output one
  buffer late, bit for bit. Tests on the M1: unit tests (arm64) pass, `dsp_pipeline_test` and the no-firmware tests pass,
  rack_e2e 262 passed / 1 failed (CC 17 0, the known one from before round B), profile_e2e all passed; UI driver
  `round_c.txt`, `round_d.txt`, `latency.txt` run on the App. Installed on the M1 (App + VST3, new bundles, arm64, ad-hoc
  signed). Branch tip: `release/2026-12-11` (merged from `roundC/speed`). Nothing for the owner's ears from this round. Open:
  the compile spike above; the DSP thread not yet tried in a real host; remaining peripheral cost (EsxiClock::exec,
  Esai::execTX / execRX, isInterruptMasked, ~8 % in the M1 profile). Next: the later rounds (Windows build, Linux,
  maintenance). Starter: repos: PVonBan/KernAmp branch release/2026-12-11, PVonBan/dci-core, PVonBan/dci-recorder8.
- 2026-12-12, round D2 (Sonnet), 4:27-5:15 AM ET. Done (M1, branch `round-d2`, merged into `release/2026-12-11`; no engine change, identity-gate
  MD5s unchanged, rack_e2e 262 passed / 1 failed = the known CC 17 0): (1) docked Rig Manager under the rack in the same
  window (1400 x 840), toggle overlay / docked / hidden (status-bar menu, Rig Manager button, `libraryView` in config.json,
  docked default); (2) drag and drop onto the rack: rig onto rig name / BROWSE = load, onto AMPLIFIER / chain amp box = amp
  only, onto CABINET = cabinet only, onto a PERFORM slot = store; IR (list or Finder .wav) onto CABINET, AMPLIFIER or the amp
  box = cabinet IR in place; targets light up orange, a drop elsewhere does nothing; (3) Amplifiers / Cabinets sections
  (343 amps / 317 cabinets in the owner's library, "Used in", filters, groups, double-click / right-click Use / drag / arrow
  keys); (4) tests: `rack_ui_test` drop matrix + hit test, `part_library_test` (new), UI script `round_d2.txt` (every drop,
  sections, refused drops, view modes, window 1400 x 840) run on the App; installed on the M1. Decisions: library sits below
  the bottom bar (the rack and bar stay put); the "cab box" target is the CABINET key only (the chain row has no cab box);
  "Profiled by" = rig author tag; gain filter Clean < 0.25, Crunch < 0.55, High Gain above (of 16383), Bass = rig category 2;
  groups are sub-rows under each section. Open: the Finder .wav drop and the window grow in a real host (Studio One) are
  untested by hand (the driver simulates the drop with the last hover point); see docs/CHECKLIST.md "Round D2". Next: the
  later rounds. Starter: repos: PVonBan/KernAmp branch release/2026-12-11, PVonBan/dci-core, PVonBan/dci-recorder8.
- 2026-12-12 to 12-13, round D3 (Sonnet), started 6:18 AM ET, merged 6:2x PM ET (the M1 queue held the first run from 6:38 AM to 5:39 PM). Done (M1, branch
  `round-d3`, merged into `release/2026-12-11`; no engine change, identity-gate MD5s unchanged, rack_e2e 288 passed / 1 failed = the known CC 17 0):
  (1) the dock's top row is the shared DCI bar (fold, undo / redo | previous / rig name / next, favourite, library | A/B, readout, OUT,
  Save, menu, zoom as one menu, Bypass); the bottom bar's Size... is gone; (2) tabs Library | Signal Chain with Overlay / Docked /
  Hidden; window 1400 x 906 docked, 506 otherwise; (3) the chain strip in signal order with section tints, chips (type colour,
  name, on / off switch), dashed "+ Add" slots, selection outline; (4) the left column follows the chip (effects with categories and
  search, Amplifiers, Cabinets), click / arrows try, Enter keeps (one UNDO step for effects), Esc goes back; drag a row onto a
  chip, chip onto chip swaps, chip out empties; (5) the editor with every parameter of the slot, own knobs, effect presets (.kfx in
  `<first library folder>/Effect Presets`), Save amp / cab (full rig copy in `Saved Amps` / `Saved Cabinets`), cabinet IR file switch and
  .wav drop; (6) rack stomp keys and Edit... select the slot in the Signal Chain tab; (7) Bypass = new host parameter (state version 7)
  with a 5 ms crossfade to the dry input. Tests: `signal_chain_test` (new), a D3 block in `rack_e2e`, UI script `round_d3.txt` (52 dumps)
  on the App; installed on the M1 as new bundles, an installer zip copied to Desktop/Installers. Decisions: dock header always present;
  amp / cab keep is a step in the rig history (the UNDO key goes there when the panel has nothing to undo), not a panel UNDO step; accent
  blue approximated as 0x8FB6F2; Library button toggles like the D2 Rig Manager button; IR-file switch re-applies the last IR (else asks
  for a .wav). Open: the look of the new bar / chain tab was never looked at (the M1 runner cannot take screenshots): hand-check
  `docs/CHECKLIST.md` "Round D3"; Bypass untried in a real host. Next: owner's look at the Signal Chain tab. Starter: repos:
  PVonBan/KernAmp branch release/2026-12-11, PVonBan/dci-core, PVonBan/dci-recorder8.
