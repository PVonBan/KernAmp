// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
#include "DockModel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace kernamp {

const char* BarItemName(BarItem i) {
  static const char* const n[] = {"fold", "undo", "redo", "prev", "rigname", "next", "favourite", "library", "compare", "readout", "out", "save", "menu", "zoom", "bypass"};
  return (size_t)i < (size_t)BarItem::Count ? n[(size_t)i] : "";
}

const char* DockModeName(DockMode m) { return m == DockMode::Overlay ? "overlay" : m == DockMode::Hidden ? "hidden" : "docked"; }

DockMode DockModeFromName(const std::string& s, DockMode def) {
  return s == "overlay" ? DockMode::Overlay : s == "hidden" ? DockMode::Hidden : s == "docked" ? DockMode::Docked : def;
}

DockLayout MakeDockLayout(float x, float y, float w, float contentH) {
  DockLayout L;
  L.bar = {x, y, x + w, y + kBarH};
  L.tabRow = {x, L.bar.b, x + w, L.bar.b + kTabRowH};
  L.content = {x, L.tabRow.b, x + w, L.tabRow.b + std::max(0.f, contentH)};
  const float cy = L.bar.cy(), hb = kBarButton / 2.f;
  auto at = [&](BarItem i) -> CRect& { return L.item[(size_t)i]; };
  auto put = [&](BarItem i, float l, float width) { at(i) = {l, cy - hb, l + width, cy + hb}; return l + width; };
  // left: fold, undo, redo
  float p = x + kBarPad;
  p = put(BarItem::Fold, p, kBarButton) + kBarGap;
  p = put(BarItem::Undo, p, kBarButton) + kBarGap;
  put(BarItem::Redo, p, kBarButton);
  // the rig group, centred on the bar: previous, name, next | favourite, library
  const float nameW = 280.f;
  const float groupW = kBarButton + kBarGap + nameW + kBarGap + kBarButton + kBarGroupGap + kBarButton + kBarGap + kBarButton;
  p = x + (w - groupW) * 0.5f;
  p = put(BarItem::Prev, p, kBarButton) + kBarGap;
  p = put(BarItem::RigName, p, nameW) + kBarGap;
  p = put(BarItem::Next, p, kBarButton) + kBarGroupGap;
  p = put(BarItem::Favourite, p, kBarButton) + kBarGap;
  put(BarItem::Library, p, kBarButton);
  // right: A/B, readout, OUT, Save, menu, zoom, bypass (right-aligned)
  const float wAB = 40.f, wRead = 96.f, wOut = 88.f, wSave = 56.f, wMenu = kBarButton, wZoom = 64.f, wBy = 64.f;
  const float rightW = wAB + kBarGap + wRead + kBarGroupGap + wOut + kBarGap + wSave + kBarGap + wMenu + kBarGap + wZoom + kBarGap + wBy;
  p = x + w - kBarPad - rightW;
  p = put(BarItem::Compare, p, wAB) + kBarGap;
  p = put(BarItem::Readout, p, wRead) + kBarGroupGap;
  p = put(BarItem::Out, p, wOut) + kBarGap;
  p = put(BarItem::Save, p, wSave) + kBarGap;
  p = put(BarItem::Menu, p, wMenu) + kBarGap;
  p = put(BarItem::Zoom, p, wZoom) + kBarGap;
  put(BarItem::Bypass, p, wBy);
  // tab row: the tabs on the left, the three modes on the right
  const float ty = L.tabRow.t + 2.f, tb = L.tabRow.b;
  L.tab[0] = {x + kBarPad, ty, x + kBarPad + 96.f, tb};
  L.tab[1] = {L.tab[0].r + kBarGap, ty, L.tab[0].r + kBarGap + 124.f, tb};
  const float mw = 72.f;
  float mr = x + w - kBarPad;
  for (int m = 2; m >= 0; --m) { L.mode[(size_t)m] = {mr - mw, ty + 2.f, mr, tb - 2.f}; mr -= mw + kBarGap; }
  return L;
}

BarItem DockBarItemAt(const DockLayout& L, float x, float y) {
  for (size_t i = 0; i < (size_t)BarItem::Count; ++i)
    if (L.item[i].contains(x, y)) return (BarItem)i;
  return BarItem::Count;
}
int DockTabAt(const DockLayout& L, float x, float y) {
  for (size_t i = 0; i < L.tab.size(); ++i) if (L.tab[i].contains(x, y)) return (int)i;
  return -1;
}
int DockModeAt(const DockLayout& L, float x, float y) {
  for (size_t i = 0; i < L.mode.size(); ++i) if (L.mode[i].contains(x, y)) return (int)i;
  return -1;
}

std::string BarRigText(int number, const std::string& name, bool edited) {
  std::string s;
  if (number > 0) s = std::to_string(number) + " ";
  s += name.empty() ? std::string("(no rig)") : name;
  if (edited) s += " *";
  return s;
}

std::string FormatOutDb(double db) {
  char b[32];
  std::snprintf(b, sizeof b, "%+.1f dB", std::fabs(db) < 0.05 ? 0.0 : db);
  std::string s = b;
  if (s.compare(0, 4, "+0.0") == 0) s = "0.0 dB";
  return s;
}

int ZoomStepFromScale(const std::string& uiScale) {
  if (uiScale.empty() || uiScale == "auto") return 0;
  const double f = std::atof(uiScale.c_str());
  if (f <= 0.0) return 0;
  int best = kZoomSteps[0];
  double bd = 1e9;
  for (int s : kZoomSteps) if (std::fabs(s - f * 100.0) < bd) { bd = std::fabs(s - f * 100.0); best = s; }
  return best;
}
std::string ZoomScaleFor(int step) {
  char b[16];
  std::snprintf(b, sizeof b, "%g", step / 100.0);
  return b;
}
std::string ZoomLabel(int step) { return step <= 0 ? std::string("Auto") : std::to_string(step) + " %"; }

}  // namespace kernamp
