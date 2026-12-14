// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
//
// VersionLabel (2026-12-14, owner request): "KernAmp 0.2.1" in the top left corner of the panel. A click opens the version menu
// (check for updates, open the releases page); a dot beside the text shows that a newer release was found. The plug-in owns the
// update check (panel/UpdateCheck.h) and the menu; this control only draws what the hooks report and reports the click.
#pragma once

#include "UpdateCheck.h"

#include "IControl.h"

#include <functional>
#include <string>

namespace kernamp {

class VersionLabel final : public iplug::igraphics::IControl {
 public:
  VersionLabel(const iplug::igraphics::IRECT& bounds, std::string version, std::function<UpdateStatus()> status,
               std::function<void(float, float)> menu)
      : IControl(bounds), m_version(std::move(version)), m_status(std::move(status)), m_menu(std::move(menu)) {
    mIgnoreMouse = false;
    SetTooltip("KernAmp version. Click: check for updates");
  }

  void Draw(iplug::igraphics::IGraphics& g) override {
    using namespace iplug::igraphics;
    const UpdateStatus s = m_status ? m_status() : UpdateStatus();
    const bool update = s.state == UpdateState::Available;
    std::string text = "KernAmp " + m_version;
    if (s.state == UpdateState::Checking) text += "  (checking...)";
    else if (update) text += "  (" + s.latest + " available)";
    const IColor c = update ? IColor(255, 255, 190, 70) : IColor(255, 168, 171, 176);
    g.DrawText(IText(12.f, c, nullptr, EAlign::Near, EVAlign::Middle), text.c_str(), mRECT);
    m_shown = s.state;
    m_shownLatest = s.latest;
  }

  bool IsDirty() override {
    const UpdateStatus s = m_status ? m_status() : UpdateStatus();
    if (s.state != m_shown || s.latest != m_shownLatest) SetDirty(false);
    return IControl::IsDirty();
  }

  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod&) override {
    if (m_menu) m_menu(x, y);
  }

 private:
  std::string m_version;
  std::function<UpdateStatus()> m_status;
  std::function<void(float, float)> m_menu;
  UpdateState m_shown = UpdateState::Idle;
  std::string m_shownLatest;
};

}  // namespace kernamp
