// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// DropTargets (round D2, 2026-12-12): what can be dropped where on the rack panel when something is dragged out of the library
// (owner, approved 2026-12-12):
//   a rig onto the LCD rig name or the BROWSE knob = load it; onto the AMPLIFIER key or the amp box of the LCD chain = its amp only;
//   onto CABINET = its cabinet only; onto a PERFORM slot (Perform mode) = store it there;
//   an amp (Amplifiers section) onto AMPLIFIER / the amp box = that amp; a cabinet onto CABINET = that cabinet;
//   an impulse response (library list or a .wav from the Finder) onto CABINET = the cabinet IR, in place (never copied);
//   an IR dropped on AMPLIFIER / the amp box does the same (owner: it was dragged to the wrong spot by mistake).
// Anything else does nothing. Pure std: the hit test takes a geometry in design units, so it runs without iPlug2
// (tests/rack_ui_test.cpp); RackPanel makes the geometry from its own layout constants.
#pragma once

namespace kernamp {

enum class DropKind { None, Rig, Amp, Cab, Ir };
enum class DropTarget { None, RigName, BrowseKnob, AmpKey, ChainAmp, CabKey, PerfSlot };
enum class DropAction { None, LoadRig, UseAmp, UseCab, LoadIrAsCab, StoreSlot };

// What dropping `kind` on `target` does (None = refused: the target is not lit while dragging).
inline DropAction ActionFor(DropTarget t, DropKind k) {
  switch (t) {
    case DropTarget::RigName:
    case DropTarget::BrowseKnob: return k == DropKind::Rig ? DropAction::LoadRig : DropAction::None;
    case DropTarget::AmpKey:
    case DropTarget::ChainAmp:
      return k == DropKind::Rig || k == DropKind::Amp ? DropAction::UseAmp : k == DropKind::Ir ? DropAction::LoadIrAsCab : DropAction::None;
    case DropTarget::CabKey: return k == DropKind::Rig || k == DropKind::Cab ? DropAction::UseCab : k == DropKind::Ir ? DropAction::LoadIrAsCab : DropAction::None;
    case DropTarget::PerfSlot: return k == DropKind::Rig ? DropAction::StoreSlot : DropAction::None;
    default: return DropAction::None;
  }
}

struct DropRect {
  float l = 0, t = 0, r = 0, b = 0;
  bool contains(float x, float y) const { return x >= l && x <= r && y >= t && y <= b; }
};

// Where the targets are, in the panel's design units (1400 x 392), and which of them exist right now (a page / mode dependent).
struct DropGeometry {
  DropRect rigName, ampKey, cabKey, chainAmp, perfSlot[5];
  float browseCx = 0, browseCy = 0, browseR = 0;
  bool rigNameOn = false;   // Browser mode, LCD home page with a rig loaded
  bool chainOn = false;     // the same condition: the chain row is showing
  bool perfOn = false;      // Perform mode, home page, a performance showing
};

struct DropHit { DropTarget target = DropTarget::None; int slot = -1; };

// The target under (x, y), considering only the ones that take `kind` (a point over a refusing target hits nothing).
inline DropHit HitDropTarget(const DropGeometry& g, DropKind kind, float x, float y) {
  auto take = [&](DropTarget t, int slot = -1) { return ActionFor(t, kind) != DropAction::None ? DropHit{t, slot} : DropHit{}; };
  if (g.chainOn && g.chainAmp.contains(x, y)) return take(DropTarget::ChainAmp);
  if (g.rigNameOn && g.rigName.contains(x, y)) return take(DropTarget::RigName);
  for (int i = 0; i < 5; ++i)
    if (g.perfOn && g.perfSlot[i].contains(x, y)) return take(DropTarget::PerfSlot, i);
  const float dx = x - g.browseCx, dy = y - g.browseCy;
  if (g.browseR > 0 && dx * dx + dy * dy <= g.browseR * g.browseR) return take(DropTarget::BrowseKnob);
  if (g.ampKey.contains(x, y)) return take(DropTarget::AmpKey);
  if (g.cabKey.contains(x, y)) return take(DropTarget::CabKey);
  return {};
}

}  // namespace kernamp
