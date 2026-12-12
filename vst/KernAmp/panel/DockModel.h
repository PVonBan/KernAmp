// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
//
// DockModel (round D3, 2026-12-12): the dock's header as plain data -- the shared DCI bar (dci-core DESIGN_GUIDE "Layout and
// hierarchy" 1, board UI1) and the tab row -- with its layout and hit tests. No iPlug2, no firmware: tests/signal_chain_test.cpp.
//
//   bar:  fold, undo / redo | previous / rig name (number, * when edited) / next, favourite, library, centred |
//         A/B, readout, OUT, Save, menu, zoom (one menu), bypass
//   tabs: Library | Signal Chain, and on the right Overlay / Docked / Hidden
#pragma once

#include "ChainModel.h"

#include <array>
#include <string>

namespace kernamp {

enum class BarItem : int { Fold, Undo, Redo, Prev, RigName, Next, Favourite, Library, Compare, Readout, Out, Save, Menu, Zoom, Bypass, Count };
const char* BarItemName(BarItem i);   // "fold", "undo", ... (the UI test dump and the checks use them)
enum class DockTab : int { Library, SignalChain, Count };
enum class DockMode : int { Overlay, Docked, Hidden, Count };
const char* DockModeName(DockMode m);   // "overlay" / "docked" / "hidden": the config.json spelling
DockMode DockModeFromName(const std::string& s, DockMode def = DockMode::Docked);

constexpr float kBarH = 38.f, kTabRowH = 28.f, kBarButton = 28.f, kBarGap = 4.f, kBarGroupGap = 12.f, kBarPad = 8.f;
constexpr float kDockContentH = 400.f;

struct DockLayout {
  CRect bar, tabRow, content;
  std::array<CRect, (size_t)BarItem::Count> item;
  std::array<CRect, (size_t)DockTab::Count> tab;
  std::array<CRect, (size_t)DockMode::Count> mode;   // Overlay, Docked, Hidden
};
// The dock's top-left at (x, y), `w` wide. `contentH` is the content area below the tab row (0 when folded / overlay / hidden).
DockLayout MakeDockLayout(float x, float y, float w, float contentH);
inline float DockHeaderH() { return kBarH + kTabRowH; }
BarItem DockBarItemAt(const DockLayout& L, float x, float y);   // BarItem::Count = none
int DockTabAt(const DockLayout& L, float x, float y);           // DockTab index, -1 none
int DockModeAt(const DockLayout& L, float x, float y);          // DockMode index, -1 none

// "12 Value Crunch *" : the number (1-based, 0 = none: left out), the name, a star when the rig has unsaved edits.
std::string BarRigText(int number, const std::string& name, bool edited);
std::string FormatOutDb(double db);   // "+1.5 dB", "-3.0 dB", "0.0 dB"

// Zoom (DESIGN_GUIDE "Resolution independence"): the steps in percent; the config keeps the factor ("1.25") or "auto".
constexpr std::array<int, 8> kZoomSteps = {75, 90, 100, 110, 125, 150, 175, 200};
int ZoomStepFromScale(const std::string& uiScale);     // the step the stored scale is nearest to (auto -> 0)
std::string ZoomScaleFor(int step);                    // "1.25" for 125
std::string ZoomLabel(int step);                       // "125 %"

}  // namespace kernamp
