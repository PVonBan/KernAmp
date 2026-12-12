// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// RackControls: the rack panel's physical controls and the interface the drawing control talks to.
// No iPlug2 dependency, so the plugin, RackEngine and the headless tests share it.
#pragma once

#include "DropTargets.h"
#include "PanelModel.h"

#include <string>

namespace kernamp {

enum class RackKnob : int {
  NoiseGate, MasterVolume, Type, Browse, Gain, Volume, DelayFeedback, DelayMix, ReverbTime, ReverbMix,
  Soft1, Soft2, Soft3, Soft4, Count
};

enum class RackButton : int {
  Input, StompA, StompB, StompC, StompD, Stomps, Amp, Eq, Cab, Stack, X, Mod, Delay, Reverb, Effects, Output,
  Soft1, Soft2, Soft3, Soft4, System, Rig, Quick, Store, Undo, Redo, Exit, OnOff, Lock, Copy, Paste,
  PageLeft, PageRight, Tap, RigUp, RigDown, RigLeft, RigRight, Count
};

// Click menus the panel asks the plug-in for (2026-12-11, owner: things reachable only by knob / key can be picked from a menu).
enum class RackMenu : int {
  Mode,        // the MODE knob
  Chain,       // a box of the signal chain on the LCD; arg 0..8 = A B C D, amp, X, MOD, DLY, REV
  TypeKnob,    // the TYPE knob: the open slot's effect types
  BrowseKnob,  // the BROWSE knob: the rig list
  Tap,         // right-click on TAP: tempo, host sync, looper
  Store,       // right-click on STORE: replace / store new / snapshot
  Undo,        // right-click on UNDO or REDO
  Knob,        // right-click on a value knob; arg = RackKnob
  // Round D (2026-12-11): right-click on INPUT / OUTPUT / SYSTEM / QUICK (arg = RackButton): jump to a page, reset the module
  Pages
};

// What the panel needs from the plugin. UI thread only.
class RackHost {
 public:
  virtual ~RackHost() = default;
  virtual const PanelState& Panel() const = 0;
  virtual double KnobValue(RackKnob k) const = 0;          // 0..1 (endless knobs: ignored)
  virtual void KnobMoved(RackKnob k, double delta) = 0;    // delta in full-scale units
  virtual void KnobReset(RackKnob k) = 0;                   // double-click: back to the rig's value (RackEngine::ResetKnob)
  virtual void ButtonPressed(RackButton b) = 0;
  // Key backlight, 0 (dark) .. 1 (lit). On the device a key is lit when its function is available in
  // the current state; TAP flashes on the beat.
  virtual float ButtonLight(RackButton b) const = 0;
  virtual int Mode() const = 0;                            // 0 off,1 tuner,2 browser,3 perform,4 profiler
  virtual void SetMode(int mode) = 0;
  // A click on the rig name on the LCD (2026-12-11, owner): the plug-in opens a menu of the browser's rigs at the
  // mouse position. Default: nothing (the headless tests have no menu).
  virtual void RigNameClicked(float /*screenX*/, float /*screenY*/) {}
  virtual void MenuRequested(RackMenu /*what*/, int /*arg*/, float /*screenX*/, float /*screenY*/) {}
  // Approved 2026-12-11 (owner): an effect dragged from one box of the LCD signal chain to another (0..8 as RackMenu::Chain;
  // never 4, the amp), and a value typed into a knob's text entry (right-click > Enter value...). Default: nothing.
  virtual void ChainDropped(int /*from*/, int /*to*/) {}
  virtual void KnobTextEntered(RackKnob /*k*/, const char* /*text*/) {}
  // Round D2 (2026-12-12): something was dragged out of the library (or a .wav from the Finder) and dropped on a lit target of the
  // panel (panel/DropTargets.h). Returns a short note of what happened ("" = nothing done). Default: nothing.
  virtual std::string DropOnRack(const DropHit& /*hit*/, DropKind /*kind*/, const std::string& /*path*/) { return std::string(); }
};

}  // namespace kernamp
