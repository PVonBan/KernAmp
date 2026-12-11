// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
#include "MorphView.h"

#include "IGraphics.h"

#include <algorithm>

namespace kernamp {

using namespace iplug;
using namespace iplug::igraphics;

MorphView::MorphView(const IRECT& bounds, RackEngine& engine, std::function<void()> changed, std::function<void(float, float)> menu)
    : IControl(bounds), m_engine(engine), m_changed(std::move(changed)), m_menu(std::move(menu)) {
  SetTooltip("MORPH key (CC 80): switches the rig's morph sound on / off. Right-click: position, key mode. "
             "Shift-drag: set the position (CC 11).");
}

void MorphView::Draw(IGraphics& g) {
  const bool has = m_engine.MorphHasTargets();
  const int pos = m_engine.MorphPosition();
  const IRECT r = mRECT;
  g.FillRoundRect(m_down ? IColor(255, 70, 74, 84) : IColor(255, 34, 36, 40), r, 4.f);
  g.DrawRoundRect(IColor(255, 80, 84, 94), r, 4.f, nullptr, 1.f);
  if (has) {   // the position as a bar along the bottom edge
    const IRECT bar(r.L + 4.f, r.B - 7.f, r.L + 4.f + (r.W() - 8.f) * (float)pos / 16383.f, r.B - 3.f);
    g.FillRoundRect(IColor(255, 255, 165, 0), bar, 2.f);
  }
  g.DrawText(IText(12.f, has ? COLOR_WHITE : IColor(255, 120, 124, 132), "Roboto-Regular", EAlign::Center, EVAlign::Middle),
             "MORPH", IRECT(r.L, r.T, r.R, r.B - 6.f));
  m_drawnPos = pos;
  m_drawnHas = has;
}

bool MorphView::IsDirty() {
  if (IControl::IsDirty()) return true;
  return m_engine.MorphPosition() != m_drawnPos || m_engine.MorphHasTargets() != m_drawnHas;
}

void MorphView::OnMouseDown(float x, float y, const IMouseMod& mod) {
  if (mod.R) { if (m_menu) m_menu(x, y); return; }
  if (!m_engine.MorphHasTargets()) { m_engine.ShowKnobValue("Morph", "no morph values in this rig"); if (m_changed) m_changed(); return; }
  if (mod.S) {
    m_slide = true;
    const float t = std::max(0.f, std::min(1.f, (x - mRECT.L) / mRECT.W()));
    m_engine.MorphSet((int)(t * 16383.f));
  } else {
    m_down = true;
    m_engine.MorphPress(true);
  }
  if (m_changed) m_changed();
  SetDirty(false);
}

void MorphView::OnMouseDrag(float x, float, float, float, const IMouseMod&) {
  if (!m_slide) return;
  const float t = std::max(0.f, std::min(1.f, (x - mRECT.L) / mRECT.W()));
  m_engine.MorphSet((int)(t * 16383.f));
  if (m_changed) m_changed();
  SetDirty(false);
}

void MorphView::OnMouseUp(float, float, const IMouseMod&) {
  if (m_down) m_engine.MorphPress(false);
  m_down = m_slide = false;
  if (m_changed) m_changed();
  SetDirty(false);
}

}  // namespace kernamp
