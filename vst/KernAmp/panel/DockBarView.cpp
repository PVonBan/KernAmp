// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
#include "DockBarView.h"

#include <algorithm>
#include <cmath>

using namespace iplug;
using namespace iplug::igraphics;

namespace kernamp {

using namespace dockstyle;

DockBarView::DockBarView(const IRECT& bounds, BarHooks hooks) : IControl(bounds), m_hooks(std::move(hooks)) { mIgnoreMouse = false; }

std::string DockBarView::TipFor(BarItem i, const BarState& s) {
  switch (i) {
    case BarItem::Fold: return s.mode == DockMode::Hidden ? "Show the library / Signal Chain panel" : "Fold the panel away";
    case BarItem::Undo: return "Undo";
    case BarItem::Redo: return "Redo";
    case BarItem::Prev: return "Previous rig";
    case BarItem::RigName: return "The rig: click to pick one from the recent rigs";
    case BarItem::Next: return "Next rig";
    case BarItem::Favourite: return s.favourite ? "Remove the rig from the favourites" : "Add the rig to the favourites";
    case BarItem::Library: return "Open the library";
    case BarItem::Compare: return "A/B: compare the edited rig with the stored one";
    case BarItem::Readout: return "The value of the control you touched last";
    case BarItem::Out: return "Output level: drag up / down, double-click for 0 dB";
    case BarItem::Save: return "Save the rig";
    case BarItem::Menu: return "Menu: rig, files, settings";
    case BarItem::Zoom: return "Zoom: the size of the window";
    case BarItem::Bypass: return s.bypassed ? "Bypass is on: the dry input plays. Click to switch it off" : "Bypass: play the dry input";
    default: return "";
  }
}

std::string DockBarView::signature() const {
  const BarState s = Current();
  char b[512];
  snprintf(b, sizeof b, "%s|%d|%d%d%d%d%d%d%d|%s|%.2f|%d|%d|%d|%d|%d", s.rigName.c_str(), s.rigNumber, s.edited, s.favourite, s.canUndo, s.canRedo,
           s.canCompare, s.comparing, s.canSave, s.readout.c_str(), s.outDb, s.bypassed, s.zoomStep, (int)s.mode, (int)s.tab, (int)m_press);
  return b;
}

bool DockBarView::IsDirty() {
  if (m_tip.tick()) SetDirty(false);
  const std::string sig = signature();
  if (sig != m_sig) { m_sig = sig; SetDirty(false); }
  return IControl::IsDirty();
}

void DockBarView::Draw(IGraphics& g) {
  const BarState s = Current();
  const DockLayout L = Layout();
  g.FillRect(Rgb(tok::bg), mRECT);
  g.FillRect(Rgb(tok::surface), R(L.bar));
  g.DrawLine(Rgb(tok::border), L.bar.l, L.bar.b - 0.5f, L.bar.r, L.bar.b - 0.5f);

  auto button = [&](BarItem it, bool lit, bool enabled = true) {
    const IRECT r = R(L.item[(size_t)it]);
    const bool pressed = m_press == it;
    uint32_t fill = pressed ? tok::border : lit ? 0x24324A : tok::raised;
    g.FillRoundRect(Rgb(fill), r, 4.f);
    g.DrawRoundRect(Rgb(lit ? tok::accent : tok::border), r, 4.f, nullptr, 1.f);
    return enabled ? (lit ? tok::accent : tok::text) : tok::edge;
  };
  auto label = [&](BarItem it, const std::string& t, uint32_t col, float size = 12.f, Weight w = Weight::SemiBold) {
    g.DrawText(Text(size, col, w, EAlign::Center), t.c_str(), R(L.item[(size_t)it]));
  };

  // left group
  { const uint32_t c = button(BarItem::Fold, s.mode != DockMode::Hidden); IconChevron(g, R(L.item[(size_t)BarItem::Fold]), s.mode != DockMode::Hidden, c); }
  { const uint32_t c = button(BarItem::Undo, false, s.canUndo); IconUndo(g, R(L.item[(size_t)BarItem::Undo]), false, c); }
  { const uint32_t c = button(BarItem::Redo, false, s.canRedo); IconUndo(g, R(L.item[(size_t)BarItem::Redo]), true, c); }
  // rig group
  { const uint32_t c = button(BarItem::Prev, false); IconTriangle(g, R(L.item[(size_t)BarItem::Prev]), true, c); }
  {
    const IRECT r = R(L.item[(size_t)BarItem::RigName]);
    g.FillRoundRect(Rgb(tok::field), r, 4.f);
    g.DrawRoundRect(Rgb(s.edited ? tok::attention : tok::border), r, 4.f, nullptr, 1.f);
    const IText t = Text(15.f, tok::text, Weight::SemiBold, EAlign::Center);
    g.DrawText(t, Fit(g, t, BarRigText(s.rigNumber, s.rigName, s.edited), r.W() - 16.f).c_str(), r);
  }
  { const uint32_t c = button(BarItem::Next, false); IconTriangle(g, R(L.item[(size_t)BarItem::Next]), false, c); }
  { const uint32_t c = button(BarItem::Favourite, s.favourite); IconStar(g, R(L.item[(size_t)BarItem::Favourite]), s.favourite, s.favourite ? tok::attention : c); }
  { const uint32_t c = button(BarItem::Library, s.tab == DockTab::Library && s.mode != DockMode::Hidden); IconList(g, R(L.item[(size_t)BarItem::Library]), c); }
  // right group
  { const uint32_t c = button(BarItem::Compare, s.comparing, s.canCompare); label(BarItem::Compare, "A/B", c); }
  {
    const IRECT r = R(L.item[(size_t)BarItem::Readout]);
    g.FillRoundRect(Rgb(tok::field), r, 4.f);
    const IText t = Text(11.f, tok::textDim, Weight::Regular, EAlign::Center);
    g.DrawText(t, Fit(g, t, s.readout, r.W() - 8.f).c_str(), r);
  }
  { button(BarItem::Out, false); const IText t = Text(12.f, tok::text, Weight::SemiBold, EAlign::Center);
    g.DrawText(t, ("OUT " + FormatOutDb(s.outDb)).c_str(), R(L.item[(size_t)BarItem::Out])); }
  { const uint32_t c = button(BarItem::Save, false, s.canSave); label(BarItem::Save, "Save", c); }
  { const uint32_t c = button(BarItem::Menu, false); IconDots(g, R(L.item[(size_t)BarItem::Menu]), c); }
  { const uint32_t c = button(BarItem::Zoom, false); label(BarItem::Zoom, s.zoomStep ? ZoomLabel(s.zoomStep) : "Auto", c, 12.f, Weight::Regular); }
  {
    const IRECT r = R(L.item[(size_t)BarItem::Bypass]);
    g.FillRoundRect(Rgb(s.bypassed ? tok::attention : tok::raised), r, 4.f);
    g.DrawRoundRect(Rgb(s.bypassed ? tok::attention : tok::border), r, 4.f, nullptr, 1.f);
    g.DrawText(Text(12.f, s.bypassed ? tok::onAccent : tok::text, Weight::SemiBold, EAlign::Center), "Bypass", r);
  }

  // tab row
  g.FillRect(Rgb(tok::bg), R(L.tabRow));
  const char* const names[] = {"Library", "Signal Chain"};
  for (int i = 0; i < (int)DockTab::Count; ++i) {
    const IRECT r = R(L.tab[(size_t)i]);
    const bool on = (int)s.tab == i;
    g.FillRoundRect(Rgb(on ? tok::surface : tok::bg), IRECT(r.L, r.T, r.R, r.B + 6.f), 4.f);
    if (on) g.FillRect(Rgb(tok::accent), IRECT(r.L + 4.f, r.T, r.R - 4.f, r.T + 2.f));
    g.DrawText(Text(13.f, on ? tok::text : tok::textFaint, Weight::SemiBold, EAlign::Center), names[i], r);
  }
  const char* const modes[] = {"Overlay", "Docked", "Hidden"};
  for (int i = 0; i < (int)DockMode::Count; ++i) {
    const IRECT r = R(L.mode[(size_t)i]);
    const bool on = (int)s.mode == i;
    g.FillRoundRect(Rgb(on ? 0x24324A : tok::raised), r, 4.f);
    g.DrawRoundRect(Rgb(on ? tok::accent : tok::border), r, 4.f, nullptr, 1.f);
    g.DrawText(Text(11.f, on ? tok::accent : tok::textDim, Weight::Regular, EAlign::Center), modes[i], r);
  }
  m_tip.draw(g, IRECT(mRECT.L, mRECT.T - 40.f, mRECT.R, mRECT.B));
}

void DockBarView::OnMouseDown(float x, float y, const IMouseMod& mod) {
  m_tip.hide();
  const DockLayout L = Layout();
  const int tab = DockTabAt(L, x, y);
  if (tab >= 0) { if (m_hooks.setTab) m_hooks.setTab((DockTab)tab); return; }
  const int mode = DockModeAt(L, x, y);
  if (mode >= 0) { if (m_hooks.setMode) m_hooks.setMode((DockMode)mode); return; }
  const BarItem it = DockBarItemAt(L, x, y);
  if (it == BarItem::Count) return;
  m_press = it;
  m_dragged = false;
  m_dragY = y;
  if (it == BarItem::Out) m_outStart = Current().outDb;
  SetDirty(false);
}

void DockBarView::OnMouseDblClick(float x, float y, const IMouseMod&) {
  if (DockBarItemAt(Layout(), x, y) == BarItem::Out && m_hooks.resetOut) m_hooks.resetOut();
}

void DockBarView::OnMouseDrag(float x, float y, float, float, const IMouseMod& mod) {
  if (m_press != BarItem::Out) return;
  if (std::fabs(y - m_dragY) > 2.f) m_dragged = true;
  const double step = (mod.S || mod.C) ? 0.01 : 0.1;   // dB per point; Shift / Ctrl / Cmd: fine
  if (m_hooks.setOut) m_hooks.setOut(std::max(-24.0, std::min(24.0, m_outStart + (double)(m_dragY - y) * step)));
}

void DockBarView::OnMouseUp(float x, float y, const IMouseMod&) {
  const BarItem it = m_press;
  m_press = BarItem::Count;
  SetDirty(false);
  if (it == BarItem::Count) return;
  const DockLayout L = Layout();
  if (it == BarItem::Out) { if (!m_dragged && m_hooks.click) m_hooks.click(it, x, y); return; }
  if (DockBarItemAt(L, x, y) == it && m_hooks.click) {
    const CRect& r = L.item[(size_t)it];
    m_hooks.click(it, r.l, r.b);   // menus open under the button
  }
}

void DockBarView::OnMouseOver(float x, float y, const IMouseMod&) {
  const BarItem it = DockBarItemAt(Layout(), x, y);
  m_tip.over(x, y, it == BarItem::Count ? std::string() : TipFor(it, Current()));
}
void DockBarView::OnMouseOut() { m_tip.out(); SetDirty(false); }

}  // namespace kernamp
