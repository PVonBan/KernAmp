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
