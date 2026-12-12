# UI test driver

The plugin has a built-in test driver, active only when environment variables are set:

- `KERNAMP_UITEST=<script>` -- `OnIdle` replays the script's steps into the front-panel control's own
  mouse handlers (`OnMouseDown/Drag/Up/Wheel`), so hit-testing, the panel model, the engine writes and
  the drawing all run as for a user. Output files are written next to the script.
- `KERNAMP_TESTINPUT=<wav>` -- the audio input is that mono 16/24-bit file, looped (a 1 s loop makes
  equal-length measurement windows comparable).

Script steps (coordinates in the 1400 x 392 panel design space; `#` starts a comment):

| step | effect |
|---|---|
| `click x y` | press + release |
| `drag x y dy [shift]` | press, move vertically by `dy` (knobs: up = more), release |
| `wheel x y d` | mouse wheel |
| `import <path>` | import an update file (kaos.bin), as the "Import kaos.bin..." button |
| `segments <dir>` | use `<dir>` as the DSP segment folder, as the "Segments..." button |
| `mode n` | turn the mode knob: 0 off, 1 tuner, 2 browser, 3 perform, 4 profiler |
| `pc n` | a MIDI Program Change with data byte n (0..127), handed over like one from the host |
| `rmlink` | the "RM Link" button (Rig Manager network device on / off) |
| `live` | the "Live" button (Live mode on / off; `dump` writes `live <frames early> mismatches <n> load <x>` and `latency <frames>`, what the host is told) |
| `dspinfo` | open / close the DSP info page (clicks go to it while it is open) |
| `rigmgr` | open / close the rig manager (clicks, wheel and keys go to it while it is open) |
| `key up\|down\|esc` | key press (rig manager: previous / next rig, close) |
| `wait ms` | pause |
| `waitready` | hold until the engine is ready (60 s max) |
| `dump name` | write `name.txt`: LCD text, LEDs, knob values, engine status, output RMS since the previous dump, NRPNs delivered |
| `snap name` | write `snap` (= name) and hold 1.5 s; `run.sh` takes a window screenshot `shots_name.png` |
| `dock tab library\|chain` / `dock mode overlay\|docked\|hidden` / `dock fold` | the dock's tabs, view mode and fold button (round D3) |
| `dock bar <item>` / `dock zoom <pct>` / `dock bypass` | click a bar item (undo, redo, prev, next, fav, library, ab, save, menu, bypass...), set the zoom, toggle Bypass |
| `chain select <slot>` / `chain click <slot>` / `chain switch <slot>` | select, click or flip the on / off switch of a chain chip (slots A B C D AMP EQ CAB X MOD DLY REV) |
| `chain search <text>` / `chain cat <name>` | the browser's search box and category pill |
| `chain try <row>` / `chain click_row <row>` / `chain key up\|down\|enter\|esc` | try a browser row, click it, press a key in the browser |
| `chain dragrow <row> <slot>` / `chain dragchip <from> <to\|out>` | drag a row onto a chip; chip onto chip (swap) or out (empty) |
| `chain ctl <i> <value>` / `chain ctldrag <i> <dy>` / `chain ctlreset <i>` | editor controls (type a value, drag, double-click reset) |
| `chain act <action>` / `chain wav <path>` | header actions (type N, on, copy, paste, reset, savepreset NAME, saveamp NAME, savecab NAME, kemper, irfile PATH); drop a .wav on the cabinet editor |
| `rackkey <slot>` / `chainedit <slot>` | the rack's stomp key and the menus' Edit... (select the slot in the chain tab when the dock is open) |

`run.sh <app-binary> <script> <input.wav>` runs a script against the standalone app on macOS.
`panel_walkthrough.txt` walks EQ, reverb on/off, noise gate, master volume, amplifier paging and a
rig step. No firmware, rig or audio ships here: point the app's config at your own data first.

The engine-level counterpart without any UI is `rack_e2e` (tests/rack_e2e.cpp).
