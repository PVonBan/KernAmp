// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
//
// SignalChainView (round D3, 2026-12-12): the dock's "Signal Chain" tab. The chain strip in signal order (Stomps A-D | Stack AMP, EQ,
// CAB | Effects X, MOD, DLY, REV) with a chip per slot, the left column that follows the selected chip (the Effects browser, the
// Amplifiers, the Cabinets) with try / keep / back, drag and drop onto the chips, and the editor of the selected slot with every
// parameter on one page. The logic that needs no iPlug2 is in ChainModel.h; the engine does the work (RackEngine::TrySlot*, PartTry*,
// ApplyEffect, MoveEffect, SetSlotType ...).
#pragma once

#include "ChainModel.h"
#include "ClickMenus.h"
#include "DockStyle.h"
#include "PartLibrary.h"
#include "RackEngine.h"

#include "IControl.h"

#include <functional>
#include <string>
#include <vector>

namespace kernamp {

struct ChainHooks {
  std::function<std::vector<PartEntry>(bool amp)> parts;        // the library's amplifiers / cabinets
  std::function<std::string()> rigLocations;                    // the library folders ('|' joined)
  std::function<void()> flush;                                  // send the panel's pending writes to the DSP (and the host parameters)
  std::function<void(const std::string&)> note;                 // a line for the status bar
  std::function<void(const std::vector<MenuItem>&, float x, float y)> menu;   // a pop-up menu (entries carry their action)
  std::function<std::string()> activeIr;                        // the cabinet IR in use ("" = the Kemper cabinet)
  std::function<std::string(const std::string&)> setIr;         // "" = back to the Kemper cabinet; returns an error text or ""
  std::function<void(const std::string& label, const std::string& value)> touched;   // the readout: "Drive", "5.0"
  std::function<void(int slot)> selected;                       // the selection changed (the plug-in keeps it for the state dump)
};

class SignalChainView final : public iplug::igraphics::IControl {
public:
  SignalChainView(const iplug::igraphics::IRECT& bounds, RackEngine& engine, ChainHooks hooks);

  void Draw(iplug::igraphics::IGraphics& g) override;
  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseDblClick(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseDrag(float x, float y, float dX, float dY, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseWheel(float x, float y, const iplug::igraphics::IMouseMod& mod, float d) override;
  void OnMouseOver(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseOut() override;
  bool OnKeyDown(float x, float y, const iplug::IKeyPress& key) override;
  void OnTextEntryCompletion(const char* str, int valIdx) override;
  void OnDrop(const char* str) override;
  bool IsDirty() override;

  // ---- the plug-in and the UI test driver ----
  void Select(int slot);                    // 0..10; ends a try
  int Selected() const { return m_sel; }
  void Refresh();                           // the library changed (tab opened): lists are read again
  bool Trying() const;
  void TryRow(int row);                     // a click / arrow key on a row of the left column
  void KeepTry();                           // Enter
  void CancelTry();                         // Esc
  int RowCount() const { return (int)m_rows.size(); }
  int CurrentRow() const { return m_row; }
  std::string RowName(int row) const { return row >= 0 && row < (int)m_rows.size() ? m_rows[(size_t)row].name : std::string(); }
  int RowByName(const std::string& name) const;
  void SetSearch(const std::string& s);
  void SetCategory(const std::string& c);
  bool DropRowOnChip(int row, int slot);    // what a drag of the row onto the chip does
  bool DragChip(int from, int to);          // to = -1: out of the strip (empties an effect slot)
  bool ClickSwitch(int slot);
  int ControlCount() const { return (int)m_controls.size(); }
  bool SetControlRaw(int index, int value); // through the editor's own path
  bool ResetControl(int index);
  std::string ControlText(int index) const;
  void EditorAction(const std::string& name);   // "type N", "copy", "paste", "reset", "savepreset NAME", "saveamp NAME", "savecab NAME", "on"
  std::string Describe() const;             // the text the UI test dump writes
  std::string PresetDir() const;
  const ChainStripLayout& StripLayout() const { return m_strip; }
  bool RowPoint(int row, float& x, float& y) const;       // where a row is on screen (the UI test driver drags through the mouse handlers)
  bool ControlPoint(int index, float& x, float& y) const;
  std::string ChipName(int slot) const;
  bool ChipOn(int slot) const;

private:
  struct Row { enum Kind { Type, Preset, Part } kind = Type; int type = 0; std::string name, sub; uint32_t color = 0; int idx = -1; };
  struct Btn { CRect r; std::function<void(float, float)> fn; std::string tip; };
  struct Cell { enum Kind { Control, Details, IrDrop } kind = Control; int control = -1; };
  RackEngine& m_engine;
  ChainHooks m_hooks;
  int m_sel = 0;
  CRect m_content;                 // the control's rect
  ChainStripLayout m_strip;
  ChainPaneLayout m_panes;
  dockstyle::Tip m_tip;
  std::string m_sig;
  // left column
  std::vector<EffectCategory> m_cats;
  std::vector<std::pair<int, std::string>> m_types;
  std::vector<EffectPreset> m_presets;
  std::vector<PartEntry> m_amps, m_cabs;
  bool m_partsLoaded[2] = {false, false};
  std::vector<Row> m_rows;
  std::string m_cat, m_search;
  int m_row = -1;
  float m_scroll = 0;
  // try
  enum class TryKind { None, Slot, Amp, Cab } m_try = TryKind::None;
  std::string m_savedIr;           // the IR in use before a cabinet try
  std::string m_lastIr;            // the last IR file used (the "IR file" switch brings it back)
  // mouse
  enum class Drag { None, Row, Chip } m_drag = Drag::None;
  int m_pressRow = -1, m_pressChip = -1;
  float m_px = 0, m_py = 0, m_mx = 0, m_my = 0;
  bool m_moved = false;
  ChainDrag m_dragKind = ChainDrag::None;
  // editor
  std::vector<PanelModel::SlotControl> m_controls;
  std::vector<Cell> m_cells;
  int m_controlsSlot = -1, m_controlsType = -2;
  std::string m_controlsRig;
  float m_edScroll = 0;
  int m_knob = -1, m_knobStart = 0;   // the control being dragged
  float m_knobY0 = 0;
  std::vector<Btn> m_btns;
  int m_textFor = -1;

  Module module(int slot) const { return ChainSlotAt(slot).module; }
  int typeIn(int slot) const;
  std::vector<int> typesInSlots() const;
  void layout();
  void rebuildControls(bool force = false);
  void rebuildLists();
  void ensureParts(bool amp);
  void clampScroll();
  void ensureVisible(int row);
  std::vector<int> acceptors() const;
  bool dropOn(ChainDrag kind, const Row* row, int from, int target);
  void applyRow(const Row& r, bool tryOnly);
  void drawStrip(iplug::igraphics::IGraphics& g);
  void drawLeft(iplug::igraphics::IGraphics& g);
  void drawEditor(iplug::igraphics::IGraphics& g);
  void drawKnob(iplug::igraphics::IGraphics& g, const ControlCell& c, int ci, const ChainTint& tint);
  void editorHeader(iplug::igraphics::IGraphics& g, const ChainTint& tint);
  int controlAt(float x, float y, bool* onValue = nullptr) const;
  std::vector<ControlCell> editorCells() const;
  CRect editorBody() const;
  void setControl(int ci, int v, bool flush = true);
  void textEntry(const CRect& r, const std::string& initial, int valIdx);
  std::string loadedPartName(bool amp) const;
  std::string partDetails(bool amp) const;
  void savePart(bool amp, const std::string& name);
  void resetSlot();
  void typeMenu(float x, float y);
  void note(const std::string& s) { if (m_hooks.note) m_hooks.note(s); }
  void flush() { if (m_hooks.flush) m_hooks.flush(); }
};

}  // namespace kernamp
