// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
#include "SignalChainView.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <set>
#include <sstream>

using namespace iplug;
using namespace iplug::igraphics;

namespace kernamp {

using namespace dockstyle;

namespace {
std::string lower(std::string s) {
  for (auto& c : s) c = (char)tolower((unsigned char)c);
  return s;
}
std::string baseName(const std::string& p) {
  const size_t s = p.find_last_of("\\/");
  return s == std::string::npos ? p : p.substr(s + 1);
}
std::string dirName(const std::string& p) {
  const size_t s = p.find_last_of("\\/");
  return s == std::string::npos ? std::string() : p.substr(0, s);
}
std::vector<std::string> words(const std::string& s) {
  std::vector<std::string> w;
  std::string cur;
  for (char c : lower(s) + " ") { if (c == ' ') { if (!cur.empty()) w.push_back(cur); cur.clear(); } else cur += c; }
  return w;
}
bool matchesAll(const std::string& hay, const std::vector<std::string>& w) {
  const std::string h = lower(hay);
  for (const auto& x : w) if (h.find(x) == std::string::npos) return false;
  return true;
}
uint32_t colorOfType(int type, void* ctx) { return ((const FirmwareUi*)ctx)->typeScreenColor(type) & 0xFFFFFF; }
const char* const kAmpFilters[] = {"All", "Clean", "Crunch", "High Gain", "Bass"};
int ampFilterOf(const std::string& cat) {
  for (int i = 1; i < 5; ++i) if (cat == kAmpFilters[i]) return i;
  return 0;
}
constexpr float kRowH = 26.f;
enum TextTag { kTagSearch = 1, kTagPreset = 2, kTagAmp = 3, kTagCab = 4, kTagControl = 100 };
}  // namespace

SignalChainView::SignalChainView(const IRECT& bounds, RackEngine& engine, ChainHooks hooks)
    : IControl(bounds), m_engine(engine), m_hooks(std::move(hooks)) {
  mIgnoreMouse = false;
  layout();
  rebuildLists();
}

void SignalChainView::layout() {
  m_content = {mRECT.L, mRECT.T, mRECT.R, mRECT.B};
  m_panes = MakeChainPanes(mRECT.L, mRECT.T, mRECT.W(), mRECT.H());
  m_strip = MakeChainStrip(m_panes.strip.l, m_panes.strip.t, m_panes.strip.w());
}

int SignalChainView::typeIn(int slot) const { return ChainIsEffectSlot(slot) ? m_engine.Model().SlotType(module(slot)) : 0; }
std::vector<int> SignalChainView::typesInSlots() const {
  std::vector<int> t((size_t)kChainSlotCount, 0);
  for (int i = 0; i < kChainSlotCount; ++i) t[(size_t)i] = typeIn(i);
  return t;
}

std::string SignalChainView::PresetDir() const {
  return EffectPresetDir(m_hooks.rigLocations ? m_hooks.rigLocations() : std::string(), m_engine.Settings().rigPath, std::string());
}

bool SignalChainView::Trying() const {
  return (m_try == TryKind::Slot && m_engine.TrySlotActive()) || ((m_try == TryKind::Amp || m_try == TryKind::Cab) && m_engine.PartTryActive());
}

// ---- chips ---------------------------------------------------------------------------------------------------------

std::string SignalChainView::loadedPartName(bool amp) const {
  const auto& i = m_engine.Info(m_engine.Settings().rigPath);
  return amp ? i.ampName : i.cabName;
}

std::string SignalChainView::ChipName(int slot) const {
  if (ChainIsEffectSlot(slot)) {
    const int t = typeIn(slot);
    return t ? m_engine.Firmware().typeName(t) : std::string();
  }
  if (ChainIsAmp(slot)) { const std::string n = loadedPartName(true); return n.empty() ? "Amplifier" : n; }
  if (ChainIsEq(slot)) return "EQ";
  const std::string ir = m_hooks.activeIr ? m_hooks.activeIr() : std::string();
  if (!ir.empty()) return baseName(ir);
  const std::string n = loadedPartName(false);
  return n.empty() ? "Cabinet" : n;
}

bool SignalChainView::ChipOn(int slot) const {
  const int n = m_engine.Model().EnableNrpn(module(slot));
  return n >= 0 && m_engine.Model().Value(n, 0) != 0;
}

// ---- left column --------------------------------------------------------------------------------------------------

void SignalChainView::ensureParts(bool amp) {
  const int k = amp ? 0 : 1;
  if (m_partsLoaded[k]) return;
  m_partsLoaded[k] = true;
  (amp ? m_amps : m_cabs) = m_hooks.parts ? m_hooks.parts(amp) : std::vector<PartEntry>();
}

void SignalChainView::Refresh() {
  m_partsLoaded[0] = m_partsLoaded[1] = false;
  m_types.clear();
  rebuildLists();
}

void SignalChainView::rebuildLists() {
  const FirmwareUi& fw = m_engine.Firmware();
  if (m_types.empty()) {
    if (const auto* l = fw.listEntries("ClassicTypes"))
      for (const auto& e : *l) if (e.first != 0) m_types.emplace_back(e.first, fw.typeName(e.first).empty() ? e.second : fw.typeName(e.first));
    m_cats = BuildEffectCategories(fw.typeSets(), m_types, &colorOfType, (void*)&fw);
  }
  m_rows.clear();
  const ChainTint tint = ChainTintOf(ChainSlotAt(m_sel).section);
  if (ChainIsEffectSlot(m_sel)) {
    m_presets = ListEffectPresets(PresetDir());
    if (m_cat != "Presets")
      for (const auto& it : FilterEffects(m_cats, m_types, m_sel, m_cat, m_search)) {
        Row r; r.kind = Row::Type; r.type = it.type; r.name = it.name; r.sub = it.category; r.color = it.color; m_rows.push_back(r);
      }
    if (m_cat.empty() || m_cat == "Presets") {
      const auto w = words(m_search);
      for (size_t i = 0; i < m_presets.size(); ++i) {
        const EffectPreset& p = m_presets[i];
        if (!ChainSlotTakesType(m_sel, p.type)) continue;
        const std::string tn = fw.typeName(p.type);
        if (!matchesAll(p.name + " " + tn + " preset", w)) continue;
        Row r; r.kind = Row::Preset; r.type = p.type; r.name = p.name; r.sub = tn + " preset"; r.color = fw.typeScreenColor(p.type) & 0xFFFFFF; r.idx = (int)i;
        m_rows.push_back(r);
      }
    }
  } else if (ChainIsAmp(m_sel) || ChainIsCab(m_sel)) {
    const bool amp = ChainIsAmp(m_sel);
    ensureParts(amp);
    const auto& list = amp ? m_amps : m_cabs;
    const int filter = amp ? ampFilterOf(m_cat) : (m_cat == "Bass" ? 4 : 0);
    const auto w = words(m_search);
    for (size_t i = 0; i < list.size(); ++i) {
      const PartEntry& e = list[i];
      if (!PartMatchesFilter(e, filter)) continue;
      if (!matchesAll(e.name + " " + e.manufacturer + " " + e.model + " " + e.speaker + " " + e.profiledBy, w)) continue;
      Row r; r.kind = Row::Part; r.name = e.name;
      r.sub = amp ? e.manufacturer + (e.model.empty() ? "" : " " + e.model) : (e.speaker.empty() ? e.manufacturer + (e.model.empty() ? "" : " " + e.model) : e.speaker);
      r.color = tint.accent; r.idx = (int)i;
      m_rows.push_back(r);
    }
  }
  // the row of what the slot holds now (no try yet)
  m_row = -1;
  if (ChainIsEffectSlot(m_sel)) {
    const int t = typeIn(m_sel);
    for (size_t i = 0; i < m_rows.size(); ++i) if (m_rows[i].kind == Row::Type && m_rows[i].type == t && t) { m_row = (int)i; break; }
  } else if (ChainIsAmp(m_sel) || ChainIsCab(m_sel)) {
    const bool amp = ChainIsAmp(m_sel);
    const auto& info = m_engine.Info(m_engine.Settings().rigPath);
    const std::string& dig = amp ? info.ampDigest : info.cabDigest;
    const auto& list = amp ? m_amps : m_cabs;
    for (size_t i = 0; i < m_rows.size(); ++i) if (m_rows[i].kind == Row::Part && !dig.empty() && list[(size_t)m_rows[i].idx].key == dig) { m_row = (int)i; break; }
  }
  m_scroll = 0;
  if (m_row >= 0) ensureVisible(m_row);
}

int SignalChainView::RowByName(const std::string& name) const {
  const std::string n = lower(name);
  for (size_t i = 0; i < m_rows.size(); ++i) if (lower(m_rows[i].name) == n) return (int)i;
  for (size_t i = 0; i < m_rows.size(); ++i) if (lower(m_rows[i].name).find(n) != std::string::npos) return (int)i;
  return -1;
}

void SignalChainView::clampScroll() {
  const float visible = m_panes.list.h();
  const float total = (float)m_rows.size() * kRowH;
  m_scroll = std::max(0.f, std::min(m_scroll, std::max(0.f, total - visible)));
}
void SignalChainView::ensureVisible(int row) {
  const float top = row * kRowH, bot = top + kRowH, vis = m_panes.list.h();
  if (top < m_scroll) m_scroll = top;
  else if (bot > m_scroll + vis) m_scroll = bot - vis;
  clampScroll();
}

void SignalChainView::Select(int slot) {
  if (slot < 0 || slot >= kChainSlotCount) return;
  if (Trying()) CancelTry();
  m_try = TryKind::None;
  const bool changed = slot != m_sel;
  m_sel = slot;
  if (changed) { m_cat.clear(); m_search.clear(); m_edScroll = 0; }
  rebuildLists();
  rebuildControls(true);
  if (m_hooks.selected) m_hooks.selected(slot);
  SetDirty(false);
}

void SignalChainView::SetSearch(const std::string& s) { m_search = s; rebuildLists(); SetDirty(false); }
void SignalChainView::SetCategory(const std::string& c) { if (Trying()) CancelTry(); m_cat = c == "All" ? std::string() : c; rebuildLists(); SetDirty(false); }

// ---- try, keep, back ------------------------------------------------------------------------------------------------

void SignalChainView::applyRow(const Row& r, bool) {
  if (ChainIsEffectSlot(m_sel)) {
    std::vector<std::pair<int, int>> vals;
    if (r.kind == Row::Preset && r.idx >= 0 && r.idx < (int)m_presets.size()) vals = m_presets[(size_t)r.idx].values;
    if (!m_engine.TrySlotActive() || m_engine.TrySlotModule() != module(m_sel)) {
      if (m_engine.TrySlotActive()) m_engine.TrySlotCancel();
      if (!m_engine.TrySlotBegin(module(m_sel))) return;
    }
    m_try = TryKind::Slot;
    m_engine.TrySlotApply(r.type, vals);
  } else if (ChainIsAmp(m_sel) || ChainIsCab(m_sel)) {
    const bool amp = ChainIsAmp(m_sel);
    const auto& list = amp ? m_amps : m_cabs;
    if (r.idx < 0 || r.idx >= (int)list.size()) return;
    if (!m_engine.PartTryActive()) {
      m_savedIr = m_hooks.activeIr ? m_hooks.activeIr() : std::string();
      m_engine.PartTryBegin();
    }
    m_try = amp ? TryKind::Amp : TryKind::Cab;
    if (m_engine.PartTryUse(list[(size_t)r.idx].rigPath, amp) && !amp && m_hooks.setIr && !(m_hooks.activeIr ? m_hooks.activeIr() : std::string()).empty())
      m_hooks.setIr("");   // the rig's cabinet is a Kemper one: it replaces an IR in use
  }
  flush();
}

void SignalChainView::TryRow(int row) {
  if (row < 0 || row >= (int)m_rows.size()) return;
  m_row = row;
  ensureVisible(row);
  applyRow(m_rows[(size_t)row], true);
  rebuildControls(true);
  SetDirty(false);
}

void SignalChainView::KeepTry() {
  if (!Trying()) return;
  const Row* r = m_row >= 0 && m_row < (int)m_rows.size() ? &m_rows[(size_t)m_row] : nullptr;
  if (m_try == TryKind::Slot && r) {
    std::vector<std::pair<int, int>> vals;
    if (r->kind == Row::Preset && r->idx >= 0 && r->idx < (int)m_presets.size()) vals = m_presets[(size_t)r->idx].values;
    m_engine.TrySlotKeep(r->type, vals);
    note("kept " + r->name + " in " + ChainSlotAt(m_sel).tag);
  } else if (m_try == TryKind::Amp || m_try == TryKind::Cab) {
    m_engine.PartTryKeep();
    note(std::string("kept ") + (m_try == TryKind::Amp ? "amp " : "cabinet ") + (r ? r->name : std::string()) + " (unsaved rig)");
  }
  m_try = TryKind::None;
  flush();
  rebuildLists();
  rebuildControls(true);
  SetDirty(false);
}

void SignalChainView::CancelTry() {
  if (m_try == TryKind::Slot && m_engine.TrySlotActive()) m_engine.TrySlotCancel();
  else if ((m_try == TryKind::Amp || m_try == TryKind::Cab) && m_engine.PartTryActive()) {
    m_engine.PartTryCancel();
    if (m_try == TryKind::Cab && !m_savedIr.empty() && m_hooks.setIr) m_hooks.setIr(m_savedIr);
  }
  m_try = TryKind::None;
  flush();
  rebuildLists();
  rebuildControls(true);
  SetDirty(false);
}

// ---- drops ------------------------------------------------------------------------------------------------------------

std::vector<int> SignalChainView::acceptors() const {
  if (m_drag == Drag::Chip) return ChainAcceptors(ChainDrag::Chip, 0, m_pressChip, typesInSlots());
  if (m_drag == Drag::Row && m_pressRow >= 0 && m_pressRow < (int)m_rows.size()) {
    const Row& r = m_rows[(size_t)m_pressRow];
    if (r.kind == Row::Part) return ChainAcceptors(m_dragKind, 0, -1, typesInSlots());
    return ChainAcceptors(ChainDrag::EffectType, r.type, -1, typesInSlots());
  }
  return {};
}

bool SignalChainView::dropOn(ChainDrag kind, const Row* row, int from, int target) {
  if (target < 0) return false;
  const std::vector<int> ty = typesInSlots();
  const ChainAction a = ChainActionFor(kind, target, row ? row->type : 0, from, ty[(size_t)target], from >= 0 ? ty[(size_t)from] : 0);
  if (a == ChainAction::None) return false;
  if (Trying()) CancelTry();
  bool ok = false;
  switch (a) {
    case ChainAction::SetType: {
      std::vector<std::pair<int, int>> vals;
      if (row->kind == Row::Preset && row->idx >= 0 && row->idx < (int)m_presets.size()) vals = m_presets[(size_t)row->idx].values;
      ok = m_engine.ApplyEffect(module(target), row->type, vals, true);
      if (ok) note(row->name + " in " + ChainSlotAt(target).tag);
      break;
    }
    case ChainAction::Swap:
      ok = m_engine.MoveEffect(module(from), module(target));
      if (ok) note(std::string(ChainSlotAt(from).tag) + " and " + ChainSlotAt(target).tag + " swapped");
      break;
    case ChainAction::UseAmp:
    case ChainAction::UseCab: {
      const bool amp = a == ChainAction::UseAmp;
      ensureParts(amp);
      const auto& list = amp ? m_amps : m_cabs;
      if (!row || row->kind != Row::Part || row->idx < 0 || row->idx >= (int)list.size()) break;
      const std::string ir = m_hooks.activeIr ? m_hooks.activeIr() : std::string();
      m_engine.PartTryBegin();
      ok = m_engine.PartTryUse(list[(size_t)row->idx].rigPath, amp);
      if (ok) {
        m_engine.PartTryKeep();
        if (!amp && !ir.empty() && m_hooks.setIr) m_hooks.setIr("");
        note(std::string(amp ? "amp " : "cabinet ") + row->name + " (unsaved rig)");
      } else m_engine.PartTryCancel();
      break;
    }
    default: break;
  }
  flush();
  if (ok) { m_try = TryKind::None; Select(target); }
  return ok;
}

bool SignalChainView::DropRowOnChip(int row, int slot) {
  if (row < 0 || row >= (int)m_rows.size()) return false;
  const Row r = m_rows[(size_t)row];
  const ChainDrag k = r.kind == Row::Part ? (ChainIsAmp(m_sel) ? ChainDrag::Amp : ChainDrag::Cab) : ChainDrag::EffectType;
  return dropOn(k, &r, -1, slot);
}

bool SignalChainView::DragChip(int from, int to) {
  if (from < 0 || from >= kChainSlotCount) return false;
  if (to < 0) {
    if (!ChainIsEffectSlot(from) || typeIn(from) == 0) return false;
    if (Trying()) CancelTry();
    const bool ok = m_engine.Model().SetSlotType(module(from), 0);
    flush();
    if (ok) { note(std::string(ChainSlotAt(from).tag) + " emptied"); Select(from); }
    return ok;
  }
  return dropOn(ChainDrag::Chip, nullptr, from, to);
}

bool SignalChainView::ClickSwitch(int slot) {
  if (slot < 0 || slot >= kChainSlotCount) return false;
  if (Trying()) CancelTry();
  const bool ok = m_engine.Model().ToggleModuleOn(module(slot));
  flush();
  SetDirty(false);
  return ok;
}

// ---- editor controls --------------------------------------------------------------------------------------------------

void SignalChainView::rebuildControls(bool force) {
  const int type = typeIn(m_sel);
  const std::string rig = m_engine.Settings().rigPath;
  if (!force && m_controlsSlot == m_sel && m_controlsType == type && m_controlsRig == rig) return;
  m_controlsSlot = m_sel; m_controlsType = type; m_controlsRig = rig;
  m_controls.clear();
  m_cells.clear();
  if (!ChainIsEffectSlot(m_sel) || type != 0) m_controls = m_engine.Model().SlotControls(module(m_sel));
  std::vector<int> order;
  if (ChainIsCab(m_sel)) {
    // the cabinet's own order: Volume, High Shift, Low Shift, Character, its details from the rig, Pure Cabinet, the rest, the IR drop
    std::set<int> used;
    for (const char* key : {"volume", "high shift", "low shift", "character"})
      for (size_t i = 0; i < m_controls.size(); ++i)
        if (!used.count((int)i) && lower(m_controls[i].label).find(key) != std::string::npos) { order.push_back((int)i); used.insert((int)i); break; }
    Cell d; d.kind = Cell::Details;
    for (int i : order) { Cell c; c.control = i; m_cells.push_back(c); }
    m_cells.push_back(d); m_cells.push_back(Cell{Cell::Control, -2});
    for (size_t i = 0; i < m_controls.size(); ++i)
      if (!used.count((int)i) && lower(m_controls[i].label).find("pure") != std::string::npos) { m_cells.push_back(Cell{Cell::Control, (int)i}); used.insert((int)i); }
    for (size_t i = 0; i < m_controls.size(); ++i) if (!used.count((int)i)) m_cells.push_back(Cell{Cell::Control, (int)i});
    m_cells.push_back(Cell{Cell::IrDrop, -1}); m_cells.push_back(Cell{Cell::Control, -2});
  } else {
    for (size_t i = 0; i < m_controls.size(); ++i) m_cells.push_back(Cell{Cell::Control, (int)i});
  }
}

CRect SignalChainView::editorBody() const {
  const CRect& b = m_panes.editBody;
  return {b.l + 8.f, b.t + 4.f, b.r - 8.f, b.b - 4.f};
}

std::vector<ControlCell> SignalChainView::editorCells() const {
  CRect b = editorBody();
  b.t -= m_edScroll;
  b.b = b.t + 100000.f;
  return LayoutControls(b, (int)m_cells.size());
}

int SignalChainView::controlAt(float x, float y, bool* onValue) const {
  if (!editorBody().contains(x, y)) return -1;
  const auto cells = editorCells();
  for (size_t i = 0; i < cells.size() && i < m_cells.size(); ++i) {
    if (m_cells[i].kind != Cell::Control || m_cells[i].control < 0) continue;
    if (cells[i].r.contains(x, y)) { if (onValue) *onValue = cells[i].value.contains(x, y); return m_cells[i].control; }
  }
  return -1;
}

std::string SignalChainView::ControlText(int i) const {
  if (i < 0 || i >= (int)m_controls.size()) return std::string();
  const auto& c = m_controls[(size_t)i];
  const int v = m_engine.Model().Value(c.nrpn, 0);
  if (c.toggle) return v ? "On" : "Off";
  return m_engine.FormatValue(c.path.c_str(), v);
}

void SignalChainView::setControl(int ci, int v, bool doFlush) {
  if (ci < 0 || ci >= (int)m_controls.size()) return;
  const auto& c = m_controls[(size_t)ci];
  m_engine.Model().SetValue(c.nrpn, std::max(c.minV, std::min(c.maxV, v)));
  if (doFlush) flush();
  if (m_hooks.touched) m_hooks.touched(c.label, ControlText(ci));
  SetDirty(false);
}

bool SignalChainView::SetControlRaw(int index, int value) {
  if (index < 0 || index >= (int)m_controls.size()) return false;
  setControl(index, value);
  return true;
}

bool SignalChainView::ResetControl(int index) {
  if (index < 0 || index >= (int)m_controls.size()) return false;
  const auto& c = m_controls[(size_t)index];
  const int v = m_engine.Model().LoadedValue(c.nrpn, c.def >= 0 ? c.def : c.minV);
  setControl(index, v);
  return true;
}

void SignalChainView::resetSlot() {
  PanelModel& m = m_engine.Model();
  const Module mod = module(m_sel);
  const std::vector<int> unit = m.ModuleUnit(mod);
  if (unit.empty()) return;
  if (Trying()) CancelTry();
  std::vector<std::pair<int, int>> vals;
  for (size_t i = 1; i < unit.size(); ++i) { const int lv = m.LoadedValue(unit[i], -1); if (lv >= 0) vals.emplace_back(unit[i], lv); }
  const int loadedType = ChainIsEffectSlot(m_sel) ? m.LoadedValue(unit[0], -1) : -1;
  if (ChainIsEffectSlot(m_sel) && loadedType >= 0 && loadedType != m.SlotType(mod)) {
    std::vector<std::pair<int, int>> nv;
    for (size_t i = 1; i < unit.size(); ++i) { const int lv = m.LoadedValue(unit[i], -1); if (lv >= 0) nv.emplace_back((int)i, lv); }   // (offset in the unit, value)
    m_engine.ApplyEffect(mod, loadedType, nv, true);
  } else {
    m.ApplyValues(vals, true);
  }
  flush();
  note(std::string(ChainSlotAt(m_sel).tag) + " back to the rig's values");
  rebuildLists();
  rebuildControls(true);
}

std::string SignalChainView::partDetails(bool amp) const {
  const auto& info = m_engine.Info(m_engine.Settings().rigPath);
  auto str = [&](int id) { const auto it = info.str.find(id); return it == info.str.end() ? std::string() : it->second; };
  std::string out;
  auto add = [&](const std::string& k, const std::string& v) { if (!v.empty()) out += (out.empty() ? "" : "\n") + k + ": " + v; };
  if (amp) {
    add("Maker", str(0x15)); add("Model", str(0x18)); add("Channel", str(0x19)); add("Pickup", str(0x1A)); add("Year", str(0x1B));
  } else {
    add("Cabinet", str(0x25) + (str(0x2A).empty() ? "" : " " + str(0x2A)));
    add("Speaker", str(0x2C) + (str(0x2D).empty() ? "" : " " + str(0x2D)));
    add("Mic", str(0x26) + (str(0x28).empty() ? "" : ", " + str(0x28)));
    add("Setup", str(0x29));
  }
  return out;
}

void SignalChainView::savePart(bool amp, const std::string& nameIn) {
  std::string base = dirName(m_engine.Settings().rigPath);
  const std::string locs = m_hooks.rigLocations ? m_hooks.rigLocations() : std::string();
  if (!locs.empty()) base = locs.substr(0, locs.find('|'));
  std::string name = nameIn;
  while (!name.empty() && name.back() == ' ') name.pop_back();
  if (name.empty()) name = loadedPartName(amp);
  if (base.empty() || name.empty()) { note("not saved: no library folder"); return; }
  std::string written;
  if (m_engine.SaveRigCopy(base + (amp ? "/Saved Amps" : "/Saved Cabinets"), name, &written)) {
    note(std::string(amp ? "amp" : "cabinet") + " saved: " + baseName(written));
    Refresh();
    rebuildLists();
  } else note("not saved: " + m_engine.Error());
}

void SignalChainView::textEntry(const CRect& r, const std::string& initial, int tag) {
  if (!GetUI()) return;
  m_textFor = tag;
  GetUI()->CreateTextEntry(*this, IText(13.f, COLOR_BLACK, "Roboto-Regular", EAlign::Near), R(r), initial.c_str(), tag);
}

void SignalChainView::OnTextEntryCompletion(const char* str, int tag) {
  const std::string s = str ? str : "";
  m_textFor = -1;
  if (tag == kTagSearch) { SetSearch(s); return; }
  if (tag == kTagPreset) {
    if (s.empty() || !ChainIsEffectSlot(m_sel)) return;
    EffectPreset p; p.name = s;
    if (!m_engine.CaptureEffect(module(m_sel), p.type, p.values) || p.type == 0) { note("nothing to save in an empty slot"); return; }
    const std::string dir = PresetDir();
    if (dir.empty()) { note("not saved: no library folder"); return; }
    const std::string f = SaveEffectPreset(dir, p);
    note(f.empty() ? "preset not saved" : "preset saved: " + baseName(f));
    rebuildLists();
    return;
  }
  if (tag == kTagAmp || tag == kTagCab) { savePart(tag == kTagAmp, s); return; }
  if (tag >= kTagControl) {
    const int ci = tag - kTagControl;
    if (ci >= 0 && ci < (int)m_controls.size()) {
      const int v = m_engine.ParseValue(m_controls[(size_t)ci].path, s);
      if (v >= 0) setControl(ci, v);
      else note("not a value: " + s);
    }
  }
}

void SignalChainView::OnDrop(const char* str) {
  if (!str || !ChainIsCab(m_sel) || !m_hooks.setIr) return;
  std::string p = str, ext = p.size() > 4 ? lower(p.substr(p.size() - 4)) : std::string();
  if (ext != ".wav") return;
  if (!m_panes.editor.contains(m_mx, m_my) && !m_strip.chip[6].contains(m_mx, m_my)) return;
  const std::string err = m_hooks.setIr(p);
  if (err.empty()) { m_lastIr = p; note("cabinet: " + baseName(p) + " (Kemper cabinet off)"); }
  else note("not loaded: " + err);
  rebuildControls(true);
  flush();
  SetDirty(false);
}

void SignalChainView::typeMenu(float x, float y) {
  if (!ChainIsEffectSlot(m_sel) || !m_hooks.menu) return;
  std::vector<MenuItem> items;
  const int slot = m_sel;
  MenuItem none; none.label = "Empty"; none.action = [this, slot] { DragChip(slot, -1); };
  items.push_back(none);
  const FirmwareUi& fw = m_engine.Firmware();
  for (const auto& cat : m_cats) {
    MenuItem sub; sub.label = cat.name; sub.separatorBefore = items.size() == 1;
    for (int t : cat.types) {
      if (!ChainSlotTakesType(slot, t)) continue;
      MenuItem e; e.label = fw.typeName(t); e.checked = typeIn(slot) == t;
      e.action = [this, slot, t] { if (Trying()) CancelTry(); m_engine.ApplyEffect(module(slot), t, {}, true); flush(); Select(slot); };
      sub.sub.push_back(e);
    }
    if (!sub.sub.empty()) items.push_back(sub);
  }
  m_hooks.menu(items, x, y);
}

void SignalChainView::EditorAction(const std::string& what) {
  std::istringstream is(what);
  std::string cmd;
  is >> cmd;
  std::string rest;
  std::getline(is, rest);
  while (!rest.empty() && rest[0] == ' ') rest.erase(rest.begin());
  const Module mod = module(m_sel);
  if (cmd == "type") { const int t = atoi(rest.c_str()); if (ChainSlotTakesType(m_sel, t)) { if (Trying()) CancelTry(); m_engine.ApplyEffect(mod, t, {}, true); flush(); Select(m_sel); } }
  else if (cmd == "on") ClickSwitch(m_sel);
  else if (cmd == "copy") { m_engine.CopyModule(mod); note(std::string(ChainSlotAt(m_sel).tag) + " copied"); }
  else if (cmd == "paste") { if (m_engine.PasteModule(mod)) { flush(); rebuildLists(); rebuildControls(true); } }
  else if (cmd == "reset") resetSlot();
  else if (cmd == "savepreset") OnTextEntryCompletion(rest.c_str(), kTagPreset);
  else if (cmd == "saveamp") savePart(true, rest);
  else if (cmd == "savecab") savePart(false, rest);
  else if (cmd == "kemper") { if (m_hooks.setIr) { const std::string cur = m_hooks.activeIr ? m_hooks.activeIr() : ""; if (!cur.empty()) m_lastIr = cur; m_hooks.setIr(""); rebuildControls(true); flush(); } }
  else if (cmd == "irfile") { if (m_hooks.setIr && !rest.empty()) { const std::string e = m_hooks.setIr(rest); if (e.empty()) m_lastIr = rest; else note("not loaded: " + e); rebuildControls(true); flush(); } }
  SetDirty(false);
}

bool SignalChainView::RowPoint(int row, float& x, float& y) const {
  if (row < 0 || row >= (int)m_rows.size()) return false;
  x = m_panes.list.l + 60.f;
  y = m_panes.list.t + (float)row * kRowH + kRowH * 0.5f - m_scroll;
  return y >= m_panes.list.t && y <= m_panes.list.b;
}

bool SignalChainView::ControlPoint(int index, float& x, float& y) const {
  const auto cells = editorCells();
  for (size_t i = 0; i < cells.size() && i < m_cells.size(); ++i)
    if (m_cells[i].kind == Cell::Control && m_cells[i].control == index) { x = cells[i].body.cx(); y = cells[i].body.cy(); return cells[i].r.b > editorBody().t && cells[i].r.t < editorBody().b; }
  return false;
}

std::string SignalChainView::Describe() const {
  std::ostringstream o;
  o << "chain: selected=" << ChainSlotAt(m_sel).tag << " trying=" << (Trying() ? 1 : 0) << " rows=" << m_rows.size() << " row=" << m_row
    << " cat=\"" << (m_cat.empty() ? "All" : m_cat) << "\" search=\"" << m_search << "\" controls=" << m_controls.size() << " presetDir=\"" << PresetDir() << "\"\n";
  for (int i = 0; i < kChainSlotCount; ++i)
    o << "chip " << ChainSlotAt(i).tag << ": name=\"" << ChipName(i) << "\" on=" << (ChipOn(i) ? 1 : 0) << " type=" << typeIn(i) << " x=" << (int)m_strip.chip[i].cx() << " y=" << (int)m_strip.chip[i].cy() << "\n";
  for (size_t i = 0; i < m_controls.size() && i < 40; ++i)
    o << "control " << i << ": " << m_controls[i].label << " = " << ControlText((int)i) << (m_controls[i].toggle ? " [switch]" : m_controls[i].knob ? "" : " [list]") << "\n";
  return o.str();
}

// ---- drawing ----------------------------------------------------------------------------------------------------------

bool SignalChainView::IsDirty() {
  if (m_tip.tick()) SetDirty(false);
  std::ostringstream o;
  o << m_sel << '|' << m_engine.Settings().rigPath << '|' << (int)m_try << m_row << '|' << (int)m_drag << '|' << m_cat << m_search << '|';
  for (int i = 0; i < kChainSlotCount; ++i) o << typeIn(i) << (ChipOn(i) ? 1 : 0) << ChipName(i) << ',';
  long long h = 0;
  for (const auto& c : m_controls) h = h * 31 + m_engine.Model().Value(c.nrpn, 0);
  o << h << '|' << (m_hooks.activeIr ? m_hooks.activeIr() : std::string());
  const std::string sig = o.str();
  if (sig != m_sig) {
    m_sig = sig;
    if (m_controlsType != typeIn(m_sel) || m_controlsRig != m_engine.Settings().rigPath) { rebuildControls(true); if (!Trying() && m_drag == Drag::None) rebuildLists(); }
    SetDirty(false);
  }
  return IControl::IsDirty();
}

void SignalChainView::drawStrip(IGraphics& g) {
  const FirmwareUi& fw = m_engine.Firmware();
  const std::vector<int> accept = (m_drag != Drag::None && m_moved) ? acceptors() : std::vector<int>();
  const bool dragging = m_drag != Drag::None && m_moved;
  for (int s = 0; s < 3; ++s) {
    const ChainTint t = ChainTintOf((ChainSection)s);
    const IRECT r = R(m_strip.section[s]);
    g.FillRoundRect(Rgb(t.panel), r, 8.f);
    g.DrawRoundRect(Rgb(t.edge), r, 8.f, nullptr, 1.f);
    DrawSpaced(g, ChainSectionTitle((ChainSection)s), m_strip.title[s].l, m_strip.title[s].cy(), 11.f, t.accent, 1.6f);
  }
  for (int i = 0; i + 1 < kChainSlotCount; ++i) {
    const CRect& a = m_strip.arrow[i];
    const float cx = a.cx(), cy = a.cy();
    g.DrawLine(Rgb(tok::edge), cx - 3.f, cy - 4.f, cx + 1.f, cy, nullptr, 1.5f);
    g.DrawLine(Rgb(tok::edge), cx + 1.f, cy, cx - 3.f, cy + 4.f, nullptr, 1.5f);
  }
  for (int i = 0; i < kChainSlotCount; ++i) {
    const CRect& c = m_strip.chip[i];
    const IRECT r = R(c);
    const ChainTint t = ChainTintOf(ChainSlotAt(i).section);
    const bool sel = i == m_sel, effect = ChainIsEffectSlot(i), empty = effect && typeIn(i) == 0;
    const bool lit = std::find(accept.begin(), accept.end(), i) != accept.end();
    g.FillRoundRect(Rgb(sel ? tok::raised : tok::surface), r, 6.f);
    if (empty) g.DrawDottedRect(Rgb(sel ? t.accent : tok::edge), r.GetPadded(-1.f), nullptr, 1.2f, 3.f);
    else g.DrawRoundRect(Rgb(tok::border), r, 6.f, nullptr, 1.f);
    const std::string tag = ChainSlotAt(i).tag;
    g.DrawText(Text(11.f, sel ? tok::text : tok::textFaint, Weight::SemiBold, EAlign::Near), tag.c_str(), IRECT(c.l + 8.f, c.t + 4.f, c.l + 60.f, c.t + 26.f));
    if (empty) {
      g.DrawText(Text(12.f, tok::textDim, Weight::Regular, EAlign::Center), "+ Add", IRECT(c.l, c.t + 26.f, c.r, c.b - 4.f));
    } else {
      const uint32_t bar = effect ? (fw.typeScreenColor(typeIn(i)) & 0xFFFFFF) : t.accent;
      g.FillRoundRect(Rgb(bar ? bar : t.accent), IRECT(c.l + 6.f, c.t + 3.f, c.r - 6.f, c.t + 6.f), 1.5f);
      const IText nt = Text(12.f, tok::text, Weight::Regular, EAlign::Near, EVAlign::Top);
      const auto lines = Wrap(g, nt, ChipName(i), m_strip.nameBox[i].w(), 2);
      for (size_t k = 0; k < lines.size(); ++k)
        g.DrawText(nt, lines[k].c_str(), IRECT(m_strip.nameBox[i].l, m_strip.nameBox[i].t + 14.f * (float)k, m_strip.nameBox[i].r, m_strip.nameBox[i].t + 14.f * (float)(k + 1)));
      if (m_engine.Model().ModuleHasSwitch(module(i))) {   // the on / off switch: position and colour
        const bool on = ChipOn(i);
        const CRect& w = m_strip.sw[i];
        const IRECT tr(w.l, w.cy() - 6.f, w.r, w.cy() + 6.f);
        g.FillRoundRect(Rgb(on ? tok::on : tok::border), tr, 6.f);
        g.FillCircle(Rgb(on ? tok::onAccent : tok::textDim), on ? tr.R - 6.f : tr.L + 6.f, tr.MH(), 4.5f);
      }
    }
    if (sel) {
      g.DrawRoundRect(Rgb(t.accent), r, 6.f, nullptr, 2.f);
      const float tx = c.cx(), ty = m_strip.strip.b;   // the pointer to the editor
      g.PathClear(); g.PathMoveTo(tx - 6.f, ty); g.PathLineTo(tx + 6.f, ty); g.PathLineTo(tx, ty + 8.f); g.PathClose();
      g.PathFill(IPattern(Rgb(t.accent)));
    }
    if (dragging) {
      if (lit) { g.FillRoundRect(Rgb(tok::focus, 60), r, 6.f); g.DrawRoundRect(Rgb(tok::focus), r, 6.f, nullptr, 2.f); }
      else g.FillRoundRect(Rgb(tok::bg, 130), r, 6.f);
    }
  }
}

void SignalChainView::drawLeft(IGraphics& g) {
  m_btns.clear();
  const CRect& L = m_panes.left;
  g.FillRoundRect(Rgb(tok::surface), R(L), 6.f);
  g.DrawRoundRect(Rgb(tok::border), R(L), 6.f, nullptr, 1.f);
  if (ChainIsEq(m_sel)) {
    g.DrawText(Text(12.f, tok::textDim, Weight::Regular, EAlign::Center), "The EQ has no library:\nits settings are in the editor.", R(L).GetPadded(-12.f));
    return;
  }
  const ChainTint tint = ChainTintOf(ChainSlotAt(m_sel).section);
  // search
  {
    const IRECT sr = R(m_panes.search);
    g.FillRoundRect(Rgb(tok::field), sr, 4.f);
    g.DrawRoundRect(Rgb(m_textFor == kTagSearch ? tok::focus : tok::border), sr, 4.f, nullptr, 1.f);
    const bool has = !m_search.empty();
    g.DrawText(Text(12.f, has ? tok::text : tok::textFaint, Weight::Regular, EAlign::Near), has ? m_search.c_str() : (ChainIsEffectSlot(m_sel) ? "Search effects" : ChainIsAmp(m_sel) ? "Search amplifiers" : "Search cabinets"), sr.GetPadded(-8.f));
    m_btns.push_back({m_panes.search, [this](float, float) { textEntry(m_panes.search, m_search, kTagSearch); }, "Search: every word has to match"});
    if (has) {
      const CRect x = {m_panes.search.r - 24.f, m_panes.search.t, m_panes.search.r, m_panes.search.b};
      g.DrawText(Text(12.f, tok::textDim, Weight::SemiBold, EAlign::Center), "x", R(x));
      m_btns.push_back({x, [this](float, float) { SetSearch(""); }, "Clear the search"});
    }
  }
  // categories
  {
    std::vector<std::pair<std::string, uint32_t>> pills;
    pills.push_back({"All", 0});
    if (ChainIsEffectSlot(m_sel)) {
      for (const auto& c : m_cats) pills.push_back({c.name, c.color});
      if (!m_presets.empty()) pills.push_back({"Presets", tint.accent});
    } else if (ChainIsAmp(m_sel)) { for (int i = 1; i < 5; ++i) pills.push_back({kAmpFilters[i], 0}); }
    else pills.push_back({"Bass", 0});
    const IText pt = Text(11.f, tok::textDim, Weight::Regular, EAlign::Center);
    float x = m_panes.cats.l, y = m_panes.cats.t;
    for (const auto& p : pills) {
      IRECT m; g.MeasureText(pt, p.first.c_str(), m);
      const float w = m.W() + 16.f + (p.second ? 10.f : 0.f);
      if (x + w > m_panes.cats.r) { x = m_panes.cats.l; y += 22.f; }
      if (y + 20.f > m_panes.cats.b + 1.f) break;
      const CRect pr = {x, y, x + w, y + 20.f};
      const bool on = (p.first == "All" && m_cat.empty()) || p.first == m_cat;
      g.FillRoundRect(Rgb(on ? 0x24324A : tok::raised), R(pr), 10.f);
      g.DrawRoundRect(Rgb(on ? tok::accent : tok::border), R(pr), 10.f, nullptr, 1.f);
      float tx = pr.l;
      if (p.second) { g.FillCircle(Rgb(p.second), pr.l + 10.f, pr.cy(), 3.5f); tx += 10.f; }
      g.DrawText(Text(11.f, on ? tok::text : tok::textDim, Weight::Regular, EAlign::Center), p.first.c_str(), IRECT(tx, pr.t, pr.r, pr.b));
      const std::string name = p.first;
      m_btns.push_back({pr, [this, name](float, float) { SetCategory(name); }, ""});
      x += w + 4.f;
    }
  }
  // the list
  const IRECT lr = R(m_panes.list);
  g.PathClipRegion(lr);
  const int first = (int)(m_scroll / kRowH);
  const int curType = ChainIsEffectSlot(m_sel) ? typeIn(m_sel) : -1;
  std::string curDigest;
  if (!ChainIsEffectSlot(m_sel)) { const auto& inf = m_engine.Info(m_engine.Settings().rigPath); curDigest = ChainIsAmp(m_sel) ? inf.ampDigest : inf.cabDigest; }
  for (int i = first; i < (int)m_rows.size(); ++i) {
    const float top = lr.T + (float)i * kRowH - m_scroll;
    if (top > lr.B) break;
    const IRECT rr(lr.L, top, lr.R - 6.f, top + kRowH);
    const Row& r = m_rows[(size_t)i];
    const bool sel = i == m_row;
    if (sel) { g.FillRect(Rgb(tok::raised), rr); g.FillRect(Rgb(tint.accent), IRECT(rr.L, rr.T, rr.L + 3.f, rr.B)); }
    else if (i & 1) g.FillRect(Rgb(tok::bg, 90), rr);
    if (r.color) g.FillRoundRect(Rgb(r.color), IRECT(rr.L + 8.f, rr.T + 6.f, rr.L + 12.f, rr.B - 6.f), 2.f);
    const IText nt = Text(13.f, tok::text, Weight::Regular, EAlign::Near);
    const float subW = std::min(120.f, rr.W() * 0.4f);
    g.DrawText(nt, Fit(g, nt, r.name, rr.W() - 40.f - subW).c_str(), IRECT(rr.L + 20.f, rr.T, rr.R - subW - 18.f, rr.B));
    const IText st = Text(11.f, tok::textFaint, Weight::Regular, EAlign::Far);
    g.DrawText(st, Fit(g, st, r.sub, subW).c_str(), IRECT(rr.R - subW - 14.f, rr.T, rr.R - 14.f, rr.B));
    const bool inRig = r.kind == Row::Type ? (r.type == curType && curType > 0)
                      : r.kind == Row::Part ? (!curDigest.empty() && r.idx >= 0 && r.idx < (int)(ChainIsAmp(m_sel) ? m_amps : m_cabs).size() && (ChainIsAmp(m_sel) ? m_amps : m_cabs)[(size_t)r.idx].key == curDigest) : false;
    if (inRig) g.FillCircle(Rgb(tok::on), rr.R - 7.f, rr.MH(), 3.f);
  }
  if (m_rows.empty())
    g.DrawText(Text(12.f, tok::textFaint, Weight::Regular, EAlign::Center), ChainIsEffectSlot(m_sel) ? "Nothing matches" : "No amplifiers or cabinets found.\nAdd a rig folder in the library.", lr.GetPadded(-10.f));
  g.PathClipRegion(IRECT());
  if ((float)m_rows.size() * kRowH > lr.H()) {   // scroll bar
    const float th = std::max(24.f, lr.H() * lr.H() / ((float)m_rows.size() * kRowH));
    const float ty = lr.T + (lr.H() - th) * (m_scroll / std::max(1.f, (float)m_rows.size() * kRowH - lr.H()));
    g.FillRoundRect(Rgb(tok::border), IRECT(lr.R - 4.f, ty, lr.R - 1.f, ty + th), 1.5f);
  }
  if (Trying()) {
    const IRECT hint(lr.L, lr.B - 20.f, lr.R, lr.B);
    g.FillRect(Rgb(0x24324A, 235), hint);
    g.DrawText(Text(11.f, tok::text, Weight::SemiBold, EAlign::Center), "Trying it: Enter keeps  -  Esc goes back", hint);
  }
}

void SignalChainView::drawKnob(IGraphics& g, const ControlCell& c, int ci, const ChainTint& tint) {
  const PanelModel::SlotControl& k = m_controls[(size_t)ci];
  const int v = m_engine.Model().Value(k.nrpn, 0);
  const IText lt = Text(11.f, tok::textDim, Weight::Regular, EAlign::Center);
  g.DrawText(lt, Fit(g, lt, k.label, c.label.w()).c_str(), R(c.label));
  const float cx = c.body.cx(), cy = c.body.cy();
  if (k.toggle) {
    const IRECT tr(cx - 17.f, cy - 9.f, cx + 17.f, cy + 9.f);
    const bool on = v != 0;
    g.FillRoundRect(Rgb(on ? tok::on : tok::border), tr, 9.f);
    g.FillCircle(Rgb(on ? tok::onAccent : tok::textDim), on ? tr.R - 9.f : tr.L + 9.f, tr.MH(), 6.5f);
  } else if (!k.knob) {
    const IRECT fr(cx - 34.f, cy - 12.f, cx + 34.f, cy + 12.f);
    g.FillRoundRect(Rgb(tok::field), fr, 4.f);
    g.DrawRoundRect(Rgb(tok::border), fr, 4.f, nullptr, 1.f);
    IconChevron(g, IRECT(fr.R - 18.f, fr.T, fr.R - 4.f, fr.B), true, tok::textDim);
  } else {
    const float rad = 17.f;
    const KnobArc a = ComputeKnobArc(v, k.minV, k.maxV, k.center);
    g.DrawArc(Rgb(tok::border), cx, cy, rad, -135.f, 135.f, nullptr, 3.f);
    const float p0 = std::min(a.a0, a.a1), p1 = std::max(a.a0, a.a1);
    if (p1 - p0 > 0.002f) g.DrawArc(Rgb(tint.accent), cx, cy, rad, -135.f + 270.f * p0, -135.f + 270.f * p1, nullptr, 3.f);
    const float pos = k.maxV > k.minV ? (float)(v - k.minV) / (float)(k.maxV - k.minV) : 0.f;
    const float ang = (-135.f + 270.f * pos) * 0.0174533f;
    g.DrawLine(Rgb(tok::text), cx + std::sin(ang) * 6.f, cy - std::cos(ang) * 6.f, cx + std::sin(ang) * (rad - 3.f), cy - std::cos(ang) * (rad - 3.f), nullptr, 2.f);
    if (a.bipolar) g.DrawLine(Rgb(tok::textFaint), cx, cy - rad - 3.f, cx, cy - rad + 1.f, nullptr, 1.5f);
  }
  const IRECT vr = R(c.value);
  g.FillRoundRect(Rgb(tok::field), vr, 3.f);
  const IText vt = Text(12.f, tok::text, Weight::Regular, EAlign::Center);
  g.DrawText(vt, Fit(g, vt, ControlText(ci), vr.W() - 4.f).c_str(), vr);
}

void SignalChainView::editorHeader(IGraphics& g, const ChainTint& tint) {
  const CRect& H = m_panes.editHeader;
  float x = H.l + 10.f;
  const float y0 = H.t + 6.f, y1 = H.b - 6.f;
  auto button = [&](const std::string& label, float w, bool enabled, bool active, std::function<void(float, float)> fn, const std::string& tip = "") {
    const CRect r = {x, y0, x + w, y1};
    g.FillRoundRect(Rgb(active ? 0x24324A : tok::raised), R(r), 4.f);
    g.DrawRoundRect(Rgb(active ? tint.accent : tok::border), R(r), 4.f, nullptr, 1.f);
    g.DrawText(Text(12.f, enabled ? (active ? tint.accent : tok::text) : tok::edge, Weight::SemiBold, EAlign::Center), label.c_str(), R(r));
    if (enabled) m_btns.push_back({r, std::move(fn), tip});
    x += w + 6.f;
  };
  auto label = [&](const std::string& s, uint32_t col, float w) {
    g.DrawText(Text(12.f, col, Weight::SemiBold, EAlign::Near), s.c_str(), IRECT(x, H.t, x + w, H.b));
    x += w + 6.f;
  };
  const Module mod = module(m_sel);
  const bool hasSwitch = m_engine.Model().ModuleHasSwitch(mod);
  auto onButton = [&]() {
    if (hasSwitch) { const bool on = ChipOn(m_sel); button(on ? "On" : "Off", 44.f, true, on, [this](float, float) { ClickSwitch(m_sel); }, "Switch the slot on or off"); }
  };
  auto copyPaste = [&](bool inMenu) {
    if (inMenu) return;
    button("Copy", 52.f, true, false, [this](float, float) { EditorAction("copy"); }, "Copy the slot's settings");
    button("Paste", 52.f, m_engine.CanPasteModule(mod), false, [this](float, float) { EditorAction("paste"); }, "Paste the copied settings");
  };
  if (ChainIsEffectSlot(m_sel)) {
    const int t = typeIn(m_sel);
    const std::string nm = t ? m_engine.Firmware().typeName(t) : std::string("Empty slot");
    const CRect r = {x, y0, x + 220.f, y1};
    g.FillRoundRect(Rgb(tok::field), R(r), 4.f);
    g.DrawRoundRect(Rgb(tok::border), R(r), 4.f, nullptr, 1.f);
    const IText nt = Text(13.f, tok::text, Weight::SemiBold, EAlign::Near);
    g.DrawText(nt, Fit(g, nt, nm, r.w() - 36.f).c_str(), IRECT(r.l + 10.f, r.t, r.r - 26.f, r.b));
    IconChevron(g, IRECT(r.r - 24.f, r.t, r.r - 6.f, r.b), true, tok::textDim);
    m_btns.push_back({r, [this, r](float, float) { typeMenu(r.l, r.b); }, "The effect in this slot: pick another type"});
    x += 226.f;
    if (t) {
      onButton(); copyPaste(false);
      button("Reset to rig", 92.f, true, false, [this](float, float) { EditorAction("reset"); }, "Put the slot back to what the rig has");
      button("Save preset...", 104.f, true, false, [this](float, float) {
        const CRect r2 = {m_panes.editHeader.l + 10.f, m_panes.editHeader.b, m_panes.editHeader.l + 330.f, m_panes.editHeader.b + 26.f};
        textEntry(r2, m_engine.Firmware().typeName(typeIn(m_sel)), kTagPreset);
      }, "Save the effect and its settings as your own preset");
    } else label("Pick an effect on the left, or drag one onto the chip", tok::textFaint, 420.f);
  } else if (ChainIsEq(m_sel)) {
    label("EQ", tok::text, 40.f);
    onButton(); copyPaste(false);
    button("Reset to rig", 92.f, true, false, [this](float, float) { EditorAction("reset"); }, "Put the EQ back to what the rig has");
  } else {
    const bool amp = ChainIsAmp(m_sel);
    if (!amp) {   // Kemper cabinet | IR file
      const bool ir = m_hooks.activeIr && !m_hooks.activeIr().empty();
      button("Kemper cabinet", 108.f, true, !ir, [this](float, float) { EditorAction("kemper"); }, "Use the rig's own cabinet");
      button("IR file", 64.f, true, ir, [this](float, float) {
        if (!m_lastIr.empty()) EditorAction("irfile " + m_lastIr); else note("drop a .wav on the editor to use it as the cabinet");
      }, "Use an impulse-response file as the cabinet (drop a .wav on the editor)");
    }
    const std::string nm = loadedPartName(amp);
    const CRect r = {x, y0, x + 280.f, y1};
    g.FillRoundRect(Rgb(tok::field), R(r), 4.f);
    g.DrawRoundRect(Rgb(tok::border), R(r), 4.f, nullptr, 1.f);
    g.DrawText(Text(10.f, tok::textFaint, Weight::SemiBold, EAlign::Near), amp ? "AMP IN THIS RIG" : "CAB IN THIS RIG", IRECT(r.l + 8.f, r.t - 1.f, r.r - 24.f, r.t + 12.f));
    const IText nt = Text(12.f, tok::text, Weight::SemiBold, EAlign::Near);
    g.DrawText(nt, Fit(g, nt, nm.empty() ? "(none)" : nm, r.w() - 38.f).c_str(), IRECT(r.l + 8.f, r.t + 11.f, r.r - 26.f, r.b));
    IconChevron(g, IRECT(r.r - 24.f, r.t, r.r - 6.f, r.b), true, tok::textDim);
    m_btns.push_back({r, [this, amp, r](float, float) {
      if (!m_hooks.menu) return;
      std::vector<MenuItem> items;
      std::istringstream is(partDetails(amp));
      std::string line;
      while (std::getline(is, line)) { MenuItem e; e.label = line; items.push_back(e); }
      MenuItem sv; sv.label = amp ? "Save amp..." : "Save cab..."; sv.separatorBefore = !items.empty(); sv.action = [this, amp] { EditorAction(amp ? "saveamp" : "savecab"); };
      items.push_back(sv);
      m_hooks.menu(items, r.l, r.b);
    }, "What is in this rig"});
    x += 286.f;
    onButton();
    button("Reset", 56.f, true, false, [this](float, float) { EditorAction("reset"); }, "Put the slot back to what the rig has");
    button(amp ? "Save amp..." : "Save cab...", 92.f, true, false, [this, amp](float, float) {
      const CRect r2 = {m_panes.editHeader.l + 10.f, m_panes.editHeader.b, m_panes.editHeader.l + 330.f, m_panes.editHeader.b + 26.f};
      textEntry(r2, loadedPartName(amp), amp ? kTagAmp : kTagCab);
    }, amp ? "Save this amp as a rig file in your library (Saved Amps)" : "Save this cabinet as a rig file in your library (Saved Cabinets)");
    button("...", 36.f, true, false, [this, mod](float px, float py) {
      if (!m_hooks.menu) return;
      MenuItem c; c.label = "Copy"; c.action = [this] { EditorAction("copy"); };
      MenuItem p; p.label = "Paste"; p.action = m_engine.CanPasteModule(mod) ? std::function<void()>([this] { EditorAction("paste"); }) : std::function<void()>();
      m_hooks.menu({c, p}, px, py);
    }, "Copy and paste the slot's settings");
  }
}

void SignalChainView::drawEditor(IGraphics& g) {
  const ChainTint tint = ChainTintOf(ChainSlotAt(m_sel).section);
  const IRECT er = R(m_panes.editor);
  g.FillRoundRect(Rgb(tint.panel), er, 6.f);
  g.DrawRoundRect(Rgb(tint.edge), er, 6.f, nullptr, 1.f);
  const CRect& H = m_panes.editHeader;
  g.FillRect(Rgb(tint.accent, 160), IRECT(H.l + 1.f, H.b - 0.5f, H.r - 1.f, H.b + 0.5f));
  editorHeader(g, tint);
  rebuildControls(false);
  const CRect body = editorBody();
  const IRECT br = R(body);
  const auto cells = editorCells();
  g.PathClipRegion(br);
  float contentB = body.t;
  for (size_t i = 0; i < cells.size() && i < m_cells.size(); ++i) {
    const Cell& cl = m_cells[i];
    const ControlCell& c = cells[i];
    contentB = std::max(contentB, c.r.b + m_edScroll);
    if (c.r.b < body.t || c.r.t > body.b) continue;
    if (cl.kind == Cell::Control && cl.control >= 0) drawKnob(g, c, cl.control, tint);
    else if (cl.kind == Cell::Details) {
      const IRECT r(c.r.l + 4.f, c.r.t + 18.f, c.r.r + (i + 1 < cells.size() && cells[i + 1].r.t == c.r.t ? kCellW : 0.f) - 4.f, c.r.b - 6.f);
      g.DrawText(Text(11.f, tok::textFaint, Weight::SemiBold, EAlign::Near), "DETAILS", IRECT(r.L, c.r.t, r.R, c.r.t + 16.f));
      g.DrawText(Text(11.f, tok::textDim, Weight::Regular, EAlign::Near, EVAlign::Top), partDetails(false).c_str(), r);
    } else if (cl.kind == Cell::IrDrop) {
      const bool two = i + 1 < cells.size() && cells[i + 1].r.t == c.r.t;
      const IRECT r(c.r.l + 4.f, c.r.t + 8.f, c.r.r + (two ? kCellW : 0.f) - 4.f, c.r.b - 8.f);
      g.DrawDottedRect(Rgb(tint.edge), r, nullptr, 1.2f, 4.f);
      const std::string ir = m_hooks.activeIr ? m_hooks.activeIr() : std::string();
      g.DrawText(Text(11.f, tok::textDim, Weight::Regular, EAlign::Center), ir.empty() ? "Drop a .wav here\nfor an impulse response" : (baseName(ir) + "\n(drop another .wav to replace)").c_str(), r.GetPadded(-4.f));
    }
  }
  g.PathClipRegion(IRECT());
  const float total = contentB - body.t + m_edScroll * 0.f;
  if (total > body.h()) {
    const float th = std::max(24.f, body.h() * body.h() / total);
    const float ty = body.t + (body.h() - th) * (m_edScroll / std::max(1.f, total - body.h()));
    g.FillRoundRect(Rgb(tok::border), IRECT(br.R - 3.f, ty, br.R, ty + th), 1.5f);
  }
  if (m_controls.empty() && !(ChainIsEffectSlot(m_sel) && typeIn(m_sel) == 0))
    g.DrawText(Text(12.f, tok::textFaint, Weight::Regular, EAlign::Center), "No settings", br);
}

void SignalChainView::Draw(IGraphics& g) {
  layout();
  g.FillRect(Rgb(tok::bg), mRECT);
  drawStrip(g);
  drawLeft(g);
  drawEditor(g);
  if (m_drag != Drag::None && m_moved) {   // the dragged thing follows the pointer
    std::string label;
    if (m_drag == Drag::Chip) label = ChipName(m_pressChip);
    else if (m_pressRow >= 0 && m_pressRow < (int)m_rows.size()) label = m_rows[(size_t)m_pressRow].name;
    const IText t = Text(12.f, tok::text, Weight::SemiBold, EAlign::Center);
    IRECT m; g.MeasureText(t, label.c_str(), m);
    const IRECT r(m_mx + 8.f, m_my + 6.f, m_mx + 8.f + m.W() + 20.f, m_my + 28.f);
    g.FillRoundRect(Rgb(tok::raised, 235), r, 4.f);
    g.DrawRoundRect(Rgb(tok::focus), r, 4.f, nullptr, 1.5f);
    g.DrawText(t, label.c_str(), r);
  }
  m_tip.draw(g, mRECT);
}

// ---- mouse and keys ---------------------------------------------------------------------------------------------------

void SignalChainView::OnMouseOver(float x, float y, const IMouseMod&) {
  m_mx = x; m_my = y;
  std::string tip;
  for (const auto& b : m_btns) if (b.r.contains(x, y)) { tip = b.tip; break; }
  if (tip.empty()) {
    const int sw = ChainSwitchAt(m_strip, x, y), ch = ChainChipAt(m_strip, x, y);
    if (sw >= 0 && m_engine.Model().ModuleHasSwitch(module(sw))) tip = "Switch on or off";
    else if (ch >= 0) tip = ChainIsEffectSlot(ch) ? "Click to edit. Drag onto another chip to swap, out of the strip to empty" : "Click to edit";
  }
  m_tip.over(x, y, tip);
}
void SignalChainView::OnMouseOut() { m_tip.out(); SetDirty(false); }

void SignalChainView::OnMouseDown(float x, float y, const IMouseMod& mod) {
  m_tip.hide();
  m_px = m_mx = x; m_py = m_my = y; m_moved = false; m_drag = Drag::None; m_pressRow = m_pressChip = -1; m_knob = -1;
  for (auto it = m_btns.rbegin(); it != m_btns.rend(); ++it)
    if (it->r.contains(x, y)) { auto fn = it->fn; if (fn) fn(x, y); SetDirty(false); return; }
  const int sw = ChainSwitchAt(m_strip, x, y);
  if (sw >= 0 && m_engine.Model().ModuleHasSwitch(module(sw))) { ClickSwitch(sw); return; }
  const int ch = ChainChipAt(m_strip, x, y);
  if (ch >= 0) { m_pressChip = ch; if (ch != m_sel) Select(ch); return; }
  if (m_panes.list.contains(x, y) && !ChainIsEq(m_sel)) {
    const int row = (int)((y - m_panes.list.t + m_scroll) / kRowH);
    if (row >= 0 && row < (int)m_rows.size()) m_pressRow = row;
    return;
  }
  bool onValue = false;
  const int ci = controlAt(x, y, &onValue);
  if (ci < 0) return;
  const auto& c = m_controls[(size_t)ci];
  if (mod.R) {
    const auto cells = editorCells();
    for (size_t i = 0; i < cells.size() && i < m_cells.size(); ++i)
      if (m_cells[i].control == ci && m_cells[i].kind == Cell::Control) { textEntry(cells[i].value, ControlText(ci), kTagControl + ci); break; }
    return;
  }
  if (c.toggle) { const int v = m_engine.Model().Value(c.nrpn, 0); setControl(ci, v ? c.minV : std::max(c.minV + 1, c.maxV)); return; }
  if (!c.knob) {
    if (!m_hooks.menu) return;
    std::vector<MenuItem> items;
    if (const auto* l = m_engine.Firmware().listEntries(c.list))
      for (const auto& e : *l) { MenuItem it; it.label = e.second; it.checked = m_engine.Model().Value(c.nrpn, 0) == e.first; const int val = e.first; it.action = [this, ci, val] { setControl(ci, val); }; items.push_back(it); }
    m_hooks.menu(items, x, y);
    return;
  }
  m_knob = ci; m_knobStart = m_engine.Model().Value(c.nrpn, 0); m_knobY0 = y;
}

void SignalChainView::OnMouseDblClick(float x, float y, const IMouseMod&) {
  const int ci = controlAt(x, y);
  if (ci >= 0 && m_controls[(size_t)ci].knob) ResetControl(ci);
}

void SignalChainView::OnMouseDrag(float x, float y, float, float, const IMouseMod& mod) {
  m_mx = x; m_my = y;
  if (m_knob >= 0) {
    const auto& c = m_controls[(size_t)m_knob];
    setControl(m_knob, DragValue(m_knobStart, m_knobY0 - y, mod.S || mod.C, c.minV, c.maxV));
    return;
  }
  if (!m_moved && (m_pressChip >= 0 || m_pressRow >= 0) && std::hypot(x - m_px, y - m_py) >= kDragStart) {
    m_moved = true;
    if (m_pressChip >= 0) { m_drag = Drag::Chip; m_dragKind = ChainDrag::Chip; }
    else {
      m_drag = Drag::Row;
      const Row& r = m_rows[(size_t)m_pressRow];
      m_dragKind = r.kind == Row::Part ? (ChainIsAmp(m_sel) ? ChainDrag::Amp : ChainDrag::Cab) : ChainDrag::EffectType;
    }
  }
  if (m_moved) SetDirty(false);
}

void SignalChainView::OnMouseUp(float x, float y, const IMouseMod&) {
  m_mx = x; m_my = y;
  const bool moved = m_moved;
  const Drag d = m_drag;
  const int row = m_pressRow, chip = m_pressChip;
  m_knob = -1; m_drag = Drag::None; m_moved = false; m_pressRow = m_pressChip = -1;
  if (d == Drag::Row && moved) {
    const int target = ChainChipAt(m_strip, x, y);
    if (row >= 0 && row < (int)m_rows.size()) { const Row r = m_rows[(size_t)row]; dropOn(m_dragKind, &r, -1, target); }
  } else if (d == Drag::Chip && moved) {
    const int target = ChainChipAt(m_strip, x, y);
    if (target >= 0) { if (target != chip) dropOn(ChainDrag::Chip, nullptr, chip, target); }
    else if (ChainDragEmpties(m_strip, chip, x, y, true)) DragChip(chip, -1);
  } else if (row >= 0 && !moved) {
    TryRow(row);
  }
  SetDirty(false);
}

void SignalChainView::OnMouseWheel(float x, float y, const IMouseMod& mod, float d) {
  if (m_panes.list.contains(x, y)) { m_scroll -= d * 3.f * kRowH; clampScroll(); SetDirty(false); return; }
  const int ci = controlAt(x, y);
  if (ci >= 0 && m_controls[(size_t)ci].knob) {
    const auto& c = m_controls[(size_t)ci];
    setControl(ci, WheelValue(m_engine.Model().Value(c.nrpn, 0), d > 0 ? 1 : -1, mod.S || mod.C, c.minV, c.maxV));
    return;
  }
  if (m_panes.editor.contains(x, y)) {
    const auto cells = editorCells();
    const float total = cells.empty() ? 0.f : cells.back().r.b + m_edScroll - editorBody().t;
    m_edScroll = std::max(0.f, std::min(m_edScroll - d * 48.f, std::max(0.f, total - editorBody().h())));
    SetDirty(false);
  }
}

bool SignalChainView::OnKeyDown(float, float, const IKeyPress& key) {
  if (m_textFor >= 0) return false;
  const bool list = ChainIsEffectSlot(m_sel) || ChainIsAmp(m_sel) || ChainIsCab(m_sel);
  if (key.VK == kVK_ESCAPE) { if (Trying()) { CancelTry(); return true; } return false; }
  if (!list) return false;
  if (key.VK == kVK_RETURN) {
    if (!Trying() && m_row >= 0) TryRow(m_row);
    KeepTry();
    return true;
  }
  if ((key.VK == kVK_DOWN || key.VK == kVK_UP) && !m_rows.empty()) { TryRow(StepRow(m_row, key.VK == kVK_DOWN ? 1 : -1, (int)m_rows.size())); return true; }
  return false;
}

}  // namespace kernamp
