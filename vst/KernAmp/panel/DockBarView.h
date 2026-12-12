// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
//
// DockBarView (round D3, 2026-12-12): the dock's header -- the shared DCI bar (dci-core DESIGN_GUIDE "Layout and hierarchy" 1) and the
// tab row (Library | Signal Chain, Overlay / Docked / Hidden). It draws what DockModel lays out and reports every click through hooks;
// the plug-in decides what an item does (it owns the engine, the menus and the host parameters).
#pragma once

#include "DockModel.h"
#include "DockStyle.h"

#include "IControl.h"

#include <functional>
#include <string>

namespace kernamp {

struct BarState {
  std::string rigName;
  int rigNumber = 0;
  bool edited = false, favourite = false, canUndo = false, canRedo = false, canCompare = false, comparing = false, canSave = false;
  std::string readout;        // what the last touched control shows ("Gain 5.0")
  double outDb = 0;
  bool bypassed = false;
  int zoomStep = 0;           // percent, 0 = auto
  DockMode mode = DockMode::Docked;
  DockTab tab = DockTab::Library;
  bool folded = false;
};

struct BarHooks {
  std::function<BarState()> state;
  std::function<void(BarItem, float x, float y)> click;       // everything but the OUT drag
  std::function<void(double db)> setOut;
  std::function<void()> resetOut;
  std::function<void(DockTab)> setTab;
  std::function<void(DockMode)> setMode;
};

class DockBarView final : public iplug::igraphics::IControl {
public:
  DockBarView(const iplug::igraphics::IRECT& bounds, BarHooks hooks);
  void Draw(iplug::igraphics::IGraphics& g) override;
  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseDblClick(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseDrag(float x, float y, float dX, float dY, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseOver(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseOut() override;
  bool IsDirty() override;

  // the layout at the control's place (the UI test driver clicks through it)
  DockLayout Layout() const { return MakeDockLayout(mRECT.L, mRECT.T, mRECT.W(), 0.f); }
  BarState Current() const { return m_hooks.state ? m_hooks.state() : BarState(); }
  static std::string TipFor(BarItem i, const BarState& s);

private:
  BarHooks m_hooks;
  dockstyle::Tip m_tip;
  std::string m_sig;
  BarItem m_press = BarItem::Count;
  double m_outStart = 0;
  float m_dragY = 0;
  bool m_dragged = false;
  std::string signature() const;
};

}  // namespace kernamp
