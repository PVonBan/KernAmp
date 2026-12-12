# Owner hand-check list (KernAmp App / VST3 on the Mac)

Tick each; note anything that fails with what you clicked. Rounds add their items here.

## Menus (Browse mode, rig page)
- [ ] Click an effect key (STOMP A-D, X, MOD, DELAY, REVERB): menu with Edit..., On, type list. Edit... opens the page; EXIT returns.
- [ ] Pick another type from that menu: the effect changes, UNDO brings the old one back.
- [ ] Click a box in the LCD chain: the same menu for that slot.
- [ ] Click the rig name on the LCD: rig menu (Recent at the top, sub-menus if the folder is big); pick one, it loads without a gap.
- [ ] MODE knob click: Off / Tuner / Browser / Perform / Profiler menu.
- [ ] TYPE knob click on an effect page: type menu. BROWSE knob click: rig menu (Perform mode: performance menu).
- [ ] Rig page soft keys 1 / 2: the full filter / sort lists, current one ticked.
- [ ] TAP right-click: Tap tempo, Follow host tempo, Looper record / stop.
- [ ] STORE right-click: Replace, Store as new rig, Snapshot, A/B compare.
- [ ] UNDO right-click: Undo, Redo, Undo every change, Undo history (pick a line = undo that many steps), A/B compare.
- [ ] Knob right-click: Reset to the rig's value, Enter value... (type "3.5" on a soft knob, "-6 dB" on a volume).
- [ ] A/B compare: the sound goes back to the stored rig, the LCD edit mark clears; any edit ends the compare and keeps your changes.

## Round D3: the dock's bar, tabs and the Signal Chain tab (2026-12-12, to hand-check)
- [ ] New instance: under the rack a bar (fold, undo / redo | previous / rig name / next, favourite, library | A/B, readout, OUT, Save, menu, zoom, bypass) and the tabs Library | Signal Chain with Overlay / Docked / Hidden at the right. The Size... button in the bottom bar is gone; the zoom menu in the bar sets 75 to 200 % and Auto.
- [ ] Docked: window 1400 x 906; overlay or hidden: 1400 x 506. Fold hides the content and brings it back in the mode it had; the choice and the tab stay after closing and reopening.
- [ ] Signal Chain: the strip shows Stomps A-D (blue), AMP / EQ / CAB (warm), X / MOD / DLY / REV (green) with arrows; chips show type colour, slot name, on / off switch; empty slots show "+ Add". Selected chip: accent outline and a pointer to the editor.
- [ ] Left column follows the chip: effects (categories, search), Amplifiers, Cabinets. Click or Up / Down tries it on this rig, Enter keeps (one UNDO step), Esc goes back to what it was. Drag a row onto a chip (DLY / REV take only their types); drag a chip out empties it; chip onto chip swaps.
- [ ] Editor: all parameters of the slot on one page; double-click a knob resets it, right-click types a value. Effect header: type menu, On, Copy, Paste, Reset to rig, Save preset... (listed in the browser afterwards). Amp header: AMP IN THIS RIG, On, Reset, Save amp..., menu. Cab header: Kemper cabinet / IR file, CAB IN THIS RIG, Volume, High / Low Shift, Character, Pure Cabinet, drop a .wav for an IR.
- [ ] Rack stomp keys (and Edit... in menus) select the slot in the Signal Chain tab when the dock is open.
- [ ] Bypass in the bar: plays the dry input with a short crossfade; it shows in the host as an automatable parameter. Try it in Studio One.

## Round D2: docked library, drop on the rack, Amplifiers / Cabinets (2026-12-12, to hand-check)
- [ ] New instance: the Rig Manager sits under the rack in the same window (window 1400 x 906 at 100 % since round D3). Status-bar menu "Library: docked / overlay / hidden" and the Rig Manager button switch; the choice stays after closing and reopening.
- [ ] Docked: resize the window by the corner: the whole thing (rack + library) scales together; the rack looks as before.
- [ ] Drag a rig from the list: while dragging, the targets that take it light up (orange): LCD rig name, BROWSE, AMPLIFIER, the amp box in the LCD chain, CABINET, and the five PERFORM slots in Perform mode. Drop on the rig name or BROWSE: the rig loads. On AMPLIFIER or the chain amp box: its amp only. On CABINET: its cabinet only (an IR in use is switched off). On a PERFORM slot: stored there (one Trash copy of the old performance). Drop anywhere else: nothing happens.
- [ ] Drag an IR from the IR list, and a .wav from Finder, onto CABINET: "cabinet: <name> (Kemper cabinet off)", the Finder file is not copied. The same onto AMPLIFIER or the chain amp box does the same.
- [ ] Library tree: Rigs / Amplifiers / Cabinets / Impulse Responses. Amplifiers and Cabinets list one row per distinct profile from all library folders with "Used in n rigs"; columns name / manufacturer / model / gain / used in / profiled by; the Clean / Crunch / High Gain / Bass chips; "By manufacturer" / "By speaker" sub-rows.
- [ ] Amplifiers: double-click, right-click "Use", or drag onto AMPLIFIER: only the amp changes (unsaved rig, STORE keeps it). Same for Cabinets on CABINET. The Up / Down arrows in the list audition each amp / cabinet on the current rig. A cabinet dragged onto AMPLIFIER (or an amp onto CABINET) is refused.
- [ ] Finder .wav drop on CABINET on macOS (the pointer position comes from the last hover over the panel): try it; the M1 UI driver only simulates it.

## Drag and drop (now)
- [ ] LCD chain: drag one effect box onto another: they swap (onto an empty box: it moves); one UNDO puts them back. DLY / REV boxes refuse other types.
- [ ] Rig Manager open: drag an IR from the IR list onto CABINET: "IR loaded", the Kemper cabinet switches off; "Kemper Cabinet" puts it back.
- [ ] Rig Manager open: drag a rig onto AMP: its amp only; onto CABINET: its cabinet only (unsaved preview, STORE offers Store New Rig).
- [ ] Drag a .wav from Finder onto the window: "1 IR loaded"; the Finder folder is unchanged (no copy).
- [ ] Drag a rig onto another folder in the tree: moved (Alt: copied); from Factory Rigs always a copy. Try it on a scratch folder first.

## Library
- [ ] Click folders in the tree: the list follows; "Add Folder..." and right-click "Remove from list" (nothing deleted on disk).
- [ ] Search box: finds rigs in every folder, all words must match.
- [ ] Right-click a column header: column menu; the choice is still there after reopening.
- [ ] Right-click a rig: Use as Amp / Cabinet, Edit Info, Rename, Favourite, Duplicate, Copy / Move to Folder, Move to Trash (goes to <folder>/Trash).
- [ ] Star column: click toggles a favourite; the Favourites filter shows it.

## Sound and host (plug-in in Studio One)
- [ ] Two or three instances on different tracks play at the same time without dropouts; the UI stays clickable while playing.
- [ ] Latency: a recorded track lines up with the dry signal (the host now compensates).
- [ ] Rig change while playing: no gap; delay / reverb tails continue.
- [ ] Save the song, close, reopen: each instance comes back with its rig and edits.
- [ ] 48 kHz song: same sound as 44.1 kHz, no aliasing hiss.
- [ ] Switch IRs while playing: note any click (no crossfade yet).
