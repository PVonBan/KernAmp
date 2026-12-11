// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// EffectButtonsView (2026-11-21): the four effect buttons I-IIII of the PROFILER Remote / Stage, which the rack front
// panel does not have, as keys in the plug-in's bottom bar. A click is a press and a release (held = held, for targets
// in Thru mode such as a freeze) when no menu callback is given. Round D (2026-12-11, owner): with one, a plain left click
// opens the button's menu (press it, see and change its targets, Thru / Toggle: ClickMenus BuildEffectButtonMenu) and a
// Shift-click presses the key as before. Right-click, or a click with Alt / Ctrl / Cmd, opens the button's assignment page on
// the LCD (RackEngine::OpenEffectButtonPage), the plug-in's counterpart of "hold the effect button and press the module
// keys". Each key has an LED like the Remote's (RackEngine::EffectButtonLed: target 1's state in its module's colour).
//
// Threading: UI thread only.
#pragma once

#include "RackEngine.h"

#include "IControl.h"

#include <array>
#include <functional>

namespace kernamp {

class EffectButtonsView : public iplug::igraphics::IControl {
 public:
  // `changed` runs after a press / release or opening the page (the plug-in flushes the panel's writes, redraws)
  // `menu(i, x, y)`: a plain left click on key i (0..3); empty = press the key
  EffectButtonsView(const iplug::igraphics::IRECT& bounds, RackEngine& engine, std::function<void()> changed,
                    std::function<void(int, float, float)> menu = {});

  void Draw(iplug::igraphics::IGraphics& g) override;
  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  bool IsDirty() override;   // also when an LED or the open page changed

 private:
  int keyAt(float x, float y) const;
  iplug::igraphics::IRECT keyRect(int i) const;

  RackEngine& m_engine;
  std::function<void()> m_changed;
  std::function<void(int, float, float)> m_menu;
  int m_down = -1;   // the key held by the mouse
  std::array<RackEngine::FxLed, 4> m_drawn{};
  int m_drawnPage = -2;
};

}  // namespace kernamp
