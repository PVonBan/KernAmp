// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
//
// MorphView (Round D, 2026-12-11): the Morph key in the plug-in's bottom bar, next to the effect buttons. The rack panel has no
// Morph key (the device takes it from the Remote or a pedal); this is the same function as CC 80 / CC 11. Left click presses
// the key (held while the button is held when the rig's key mode is "held", else each press toggles); right-click
// opens the Morph menu (position steps, key mode); Shift-drag moves the position directly. A bar shows the position.
#pragma once

#include "IControl.h"
#include "RackEngine.h"

#include <functional>

namespace kernamp {

class MorphView : public iplug::igraphics::IControl {
 public:
  // `changed`: after an action that wrote parameters (the plug-in flushes and redraws); `menu(x, y)`: right-click.
  MorphView(const iplug::igraphics::IRECT& bounds, RackEngine& engine, std::function<void()> changed,
            std::function<void(float, float)> menu);
  void Draw(iplug::igraphics::IGraphics& g) override;
  bool IsDirty() override;
  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseDrag(float x, float y, float dX, float dY, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override;

 private:
  RackEngine& m_engine;
  std::function<void()> m_changed;
  std::function<void(float, float)> m_menu;
  bool m_down = false, m_slide = false;
  int m_drawnPos = -1;
  bool m_drawnHas = false;
};

}  // namespace kernamp
