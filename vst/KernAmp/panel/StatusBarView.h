// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
//
// StatusBarView (Round D, 2026-12-11): the plug-in's status line (engine state, firmware, DSP load) as a text control that
// also takes a click: left or right click opens the status menu (what it says in full, copy it, DSP info, restart the
// engine, Live mode). A text control draws no tooltip of its own, so it has one set here.
#pragma once

#include "IControls.h"

#include <functional>

namespace kernamp {

class StatusBarView : public iplug::igraphics::ITextControl {
 public:
  StatusBarView(const iplug::igraphics::IRECT& bounds, const char* str, const iplug::igraphics::IText& text,
                std::function<void(float, float)> menu)
      : ITextControl(bounds, str, text), m_menu(std::move(menu)) {
    SetTooltip("Status: engine state, firmware, DSP load. Click: menu (copy, DSP info, restart the engine, Live mode)");
  }
  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod&) override { if (m_menu) m_menu(x, y); }

 private:
  std::function<void(float, float)> m_menu;
};

}  // namespace kernamp
