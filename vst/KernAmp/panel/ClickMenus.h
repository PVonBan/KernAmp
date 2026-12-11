// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
//
// ClickMenus: the content of the plug-in's click menus as plain data (Round D, 2026-12-11, owner: right-click menus for
// Morph, the effect buttons, SYSTEM / QUICK / INPUT / OUTPUT, the status bar, undo for rig changes). No iPlug2: the plug-in
// turns a MenuItem list into a native pop-up menu (KernAmp::ShowActionMenu), the headless tests walk the same list and run
// the actions, and the UI test driver picks an entry by its label.
#pragma once

#include "RackControls.h"
#include "RackEngine.h"

#include <functional>
#include <string>
#include <vector>

namespace kernamp {

struct MenuItem {
  std::string label;
  std::function<void()> action;   // empty = a disabled heading
  bool checked = false;
  bool separatorBefore = false;
  std::vector<MenuItem> sub;      // non-empty = a submenu
};

// Finds an entry by its label, searching submenus (exact match first, then "starts with"); nullptr if none.
const MenuItem* FindMenuItem(const std::vector<MenuItem>& items, const std::string& label);
// A flat text listing, one line per entry, submenus indented ("[x]" checked, "(off)" disabled): what the UI test dump writes.
std::string MenuToText(const std::vector<MenuItem>& items, int depth = 0);

// Right-click on INPUT / OUTPUT / SYSTEM / QUICK: every edit page of the module (labelled with its parameters) to jump to,
// and for INPUT "Reset the module to the rig's values". `b` is the key; any other key gives the same for its own module.
std::vector<MenuItem> BuildPagesMenu(RackEngine& engine, RackButton b);
// The Morph control: the key (press / toggle), the position in steps, the key's mode (held / toggles), the ramp times.
std::vector<MenuItem> BuildMorphMenu(RackEngine& engine);
// Effect buttons I-IIII, left click: press the key, then the assigned targets (each with Thru / Toggle and Remove), "Add a
// target" with the firmware's list, "Clear all", and the LCD assignment page.
std::vector<MenuItem> BuildEffectButtonMenu(RackEngine& engine, int index);
// Undo for rig changes: "Back to <rig>", "Forward to <rig>", and the history of the last rigs (choosing one goes there).
std::vector<MenuItem> BuildRigHistoryItems(RackEngine& engine);

}  // namespace kernamp
