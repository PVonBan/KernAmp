// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
#include "ChainModel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace kernamp {

namespace fs = std::filesystem;

namespace {
const ChainSlotDef kSlots[kChainSlotCount] = {
    {Module::StompA, "A", ChainSection::Stomps},   {Module::StompB, "B", ChainSection::Stomps},
    {Module::StompC, "C", ChainSection::Stomps},   {Module::StompD, "D", ChainSection::Stomps},
    {Module::Amp, "AMP", ChainSection::Stack},     {Module::Eq, "EQ", ChainSection::Stack},
    {Module::Cab, "CAB", ChainSection::Stack},     {Module::X, "X", ChainSection::Effects},
    {Module::Mod, "MOD", ChainSection::Effects},   {Module::Delay, "DLY", ChainSection::Effects},
    {Module::Reverb, "REV", ChainSection::Effects}};

std::string lowerS(std::string s) {
  for (auto& c : s) c = (char)tolower((unsigned char)c);
  return s;
}
std::vector<std::string> words(const std::string& s) {
  std::vector<std::string> w;
  std::string cur;
  for (char c : lowerS(s) + " ") {
    if (c == ' ' || c == '\t') { if (!cur.empty()) w.push_back(cur); cur.clear(); }
    else cur += c;
  }
  return w;
}
}  // namespace

const ChainSlotDef& ChainSlotAt(int i) { return kSlots[std::max(0, std::min(kChainSlotCount - 1, i))]; }

int ChainIndexOf(Module m) {
  for (int i = 0; i < kChainSlotCount; ++i)
    if (kSlots[i].module == m) return i;
  return -1;
}

const char* ChainSectionTitle(ChainSection s) { return s == ChainSection::Stomps ? "STOMPS" : s == ChainSection::Stack ? "STACK" : "EFFECTS"; }

ChainTint ChainTintOf(ChainSection s) {
  switch (s) {
    case ChainSection::Stomps: return {0x1A2230, 0x31456B, 0x7FB2FF};   // cool blue
    case ChainSection::Stack: return {0x2A2119, 0x6B4F31, 0xE8A862};    // warm
    default: return {0x172620, 0x2F6B4A, 0x5BC98A};                      // green
  }
}

// ---- geometry ----------------------------------------------------------------------------------------------------

float ChainStripHeight() { return 4.f + kTitleH + kChipH + 8.f; }

ChainStripLayout MakeChainStrip(float x, float y, float w) {
  ChainStripLayout L;
  const float pad = 8.f, H = ChainStripHeight();
  // chips keep kChipW unless the strip is too narrow for the smallest gaps
  float chipW = kChipW;
  const float minUnit = 4.f;
  const float fixed = 3.f * 2.f * pad;
  if (w - fixed - (2.f * 2.f + 8.f) * minUnit < kChipW * kChainSlotCount) chipW = std::max(24.f, (w - fixed - (2.f * 2.f + 8.f) * minUnit) / kChainSlotCount);
  const float free = w - fixed - chipW * kChainSlotCount;
  const float unit = std::max(minUnit, free / (2.f * 2.f + 8.f));   // two section gaps of 2 units, eight chip gaps of 1
  const float g1 = unit, g2 = 2.f * unit;
  L.strip = {x, y, x + w, y + H};
  float cx = x;
  int slot = 0;
  for (int s = 0; s < 3; ++s) {
    const int n = ChainSlotCountIn((ChainSection)s);
    const float pw = 2.f * pad + n * chipW + (n - 1) * g1;
    L.section[s] = {cx, y, cx + pw, y + H};
    L.title[s] = {cx + pad, y + 4.f, cx + pw - pad, y + 4.f + kTitleH};
    float chipL = cx + pad;
    for (int k = 0; k < n; ++k, ++slot) {
      CRect c = {chipL, y + 4.f + kTitleH, chipL + chipW, y + 4.f + kTitleH + kChipH};
      L.chip[slot] = c;
      L.sw[slot] = {c.r - 4.f - kSwitchSize, c.t + 6.f, c.r - 4.f, c.t + 6.f + kSwitchSize};
      L.nameBox[slot] = {c.l + 6.f, c.t + 30.f, c.r - 6.f, c.b - 6.f};
      chipL += chipW + g1;
    }
    cx += pw + g2;
  }
  for (int i = 0; i + 1 < kChainSlotCount; ++i) {
    const CRect& a = L.chip[i];
    const CRect& b = L.chip[i + 1];
    L.arrow[i] = {a.r, a.cy() - 10.f, b.l, a.cy() + 10.f};
  }
  return L;
}

int ChainChipAt(const ChainStripLayout& L, float x, float y) {
  for (int i = 0; i < kChainSlotCount; ++i)
    if (L.chip[i].contains(x, y)) return i;
  return -1;
}

int ChainSwitchAt(const ChainStripLayout& L, float x, float y) {
  for (int i = 0; i < kChainSlotCount; ++i)
    if (L.sw[i].contains(x, y)) return i;
  return -1;
}

ChainPaneLayout MakeChainPanes(float x, float y, float w, float h) {
  ChainPaneLayout P;
  const float gap = 8.f, leftW = 320.f;
  const float stripH = ChainStripHeight();
  P.strip = {x + gap, y + gap, x + w - gap, y + gap + stripH};
  const float top = P.strip.b + gap;
  P.left = {x + gap, top, x + gap + leftW, y + h - gap};
  P.editor = {P.left.r + gap, top, x + w - gap, y + h - gap};
  P.search = {P.left.l, P.left.t, P.left.r, P.left.t + 28.f};
  P.cats = {P.left.l, P.search.b + 4.f, P.left.r, P.search.b + 4.f + 44.f};
  P.list = {P.left.l, P.cats.b + 4.f, P.left.r, P.left.b};
  P.editHeader = {P.editor.l, P.editor.t, P.editor.r, P.editor.t + 40.f};
  P.editBody = {P.editor.l, P.editHeader.b + 4.f, P.editor.r, P.editor.b};
  return P;
}

// ---- drags -------------------------------------------------------------------------------------------------------

bool ChainSlotTakesType(int slot, int type) {
  if (!ChainIsEffectSlot(slot)) return false;
  if (type == 0) return true;
  if (slot == 9) return type >= 145 && type <= 166;   // DLY
  if (slot == 10) return type >= 177 && type <= 193;  // REV
  return true;
}

ChainAction ChainActionFor(ChainDrag kind, int target, int type, int from, int typeInTarget, int typeInFrom) {
  if (target < 0 || target >= kChainSlotCount) return ChainAction::None;
  switch (kind) {
    case ChainDrag::EffectType: return ChainSlotTakesType(target, type) && type != 0 ? ChainAction::SetType : ChainAction::None;
    case ChainDrag::Chip:
      if (!ChainIsEffectSlot(from) || !ChainIsEffectSlot(target) || from == target) return ChainAction::None;
      return ChainSlotTakesType(target, typeInFrom) && ChainSlotTakesType(from, typeInTarget) ? ChainAction::Swap : ChainAction::None;
    case ChainDrag::Amp: return ChainIsAmp(target) ? ChainAction::UseAmp : ChainAction::None;
    case ChainDrag::Cab: return ChainIsCab(target) ? ChainAction::UseCab : ChainAction::None;
    case ChainDrag::Rig: return ChainIsAmp(target) ? ChainAction::UseAmp : ChainIsCab(target) ? ChainAction::UseCab : ChainAction::None;
    case ChainDrag::Ir: return ChainIsAmp(target) || ChainIsCab(target) ? ChainAction::LoadIrAsCab : ChainAction::None;
    default: return ChainAction::None;
  }
}

std::vector<int> ChainAcceptors(ChainDrag kind, int type, int from, const std::vector<int>& typeInSlot) {
  std::vector<int> out;
  for (int i = 0; i < kChainSlotCount; ++i) {
    const int tIn = i < (int)typeInSlot.size() ? typeInSlot[(size_t)i] : 0;
    const int tFrom = from >= 0 && from < (int)typeInSlot.size() ? typeInSlot[(size_t)from] : 0;
    if (ChainActionFor(kind, i, type, from, tIn, tFrom) != ChainAction::None) out.push_back(i);
  }
  return out;
}

bool ChainDragEmpties(const ChainStripLayout& L, int from, float x, float y, bool moved) {
  if (!moved || !ChainIsEffectSlot(from)) return false;
  if (L.strip.contains(x, y)) return false;   // released over the strip (on a chip it swaps, between chips it does nothing)
  return true;
}

// ---- Effects browser ---------------------------------------------------------------------------------------------

namespace {
std::string categoryName(const std::string& set) {
  std::string n = set;
  const std::string sfx = "ColorSet";
  if (n.size() > sfx.size() && n.compare(n.size() - sfx.size(), sfx.size(), sfx) == 0) n.resize(n.size() - sfx.size());
  std::string out;
  for (size_t i = 0; i < n.size(); ++i) {
    if (i > 0 && isupper((unsigned char)n[i]) && !isupper((unsigned char)n[i - 1])) out += ' ';
    out += n[i];
  }
  return out.empty() ? set : out;
}
}  // namespace

std::vector<EffectCategory> BuildEffectCategories(const std::vector<std::pair<std::string, std::vector<int>>>& sets,
                                                  const std::vector<std::pair<int, std::string>>& types,
                                                  uint32_t (*colorOf)(int, void*), void* ctx) {
  std::vector<EffectCategory> cats;
  std::map<int, size_t> catOf;
  std::set<std::string> seen;
  for (const auto& s : sets) {
    const std::string sfx = "ColorSet";
    if (s.first.size() <= sfx.size() || s.first.compare(s.first.size() - sfx.size(), sfx.size(), sfx) != 0) continue;
    if (!seen.insert(s.first).second) continue;
    EffectCategory c;
    c.name = categoryName(s.first);
    cats.push_back(c);
    std::set<int> members(s.second.begin(), s.second.end());
    for (const auto& t : types)
      if (t.first != 0 && members.count(t.first) && !catOf.count(t.first)) catOf[t.first] = cats.size() - 1;
  }
  EffectCategory other;
  other.name = "Other";
  cats.push_back(other);
  for (const auto& t : types) {
    if (t.first == 0) continue;
    const auto it = catOf.find(t.first);
    cats[it == catOf.end() ? cats.size() - 1 : it->second].types.push_back(t.first);
  }
  std::vector<EffectCategory> out;
  for (auto& c : cats) {
    if (c.types.empty()) continue;
    uint32_t col = 0;
    for (int t : c.types) {
      const uint32_t v = colorOf ? colorOf(t, ctx) : 0;
      if (v > 1) { col = v; break; }
    }
    c.color = col ? col : tok::textFaint;
    out.push_back(std::move(c));
  }
  return out;
}

std::vector<EffectItem> FilterEffects(const std::vector<EffectCategory>& cats, const std::vector<std::pair<int, std::string>>& types,
                                      int slot, const std::string& category, const std::string& search) {
  std::map<int, std::string> nameOf;
  for (const auto& t : types) nameOf[t.first] = t.second;
  const auto w = words(search);
  std::vector<EffectItem> out;
  for (const auto& c : cats) {
    if (!category.empty() && c.name != category) continue;
    for (int t : c.types) {
      if (!ChainSlotTakesType(slot, t)) continue;
      const auto it = nameOf.find(t);
      if (it == nameOf.end()) continue;
      const std::string hay = lowerS(it->second + " " + c.name);
      bool all = true;
      for (const auto& x : w)
        if (hay.find(x) == std::string::npos) { all = false; break; }
      if (!all) continue;
      out.push_back({t, it->second, c.name, c.color});
    }
  }
  return out;
}

// ---- effect presets ----------------------------------------------------------------------------------------------

std::string SafePresetName(const std::string& name) {
  std::string out;
  for (unsigned char c : name) out += (c < 32 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') ? '-' : (char)c;
  while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
  size_t b = 0;
  while (b < out.size() && (out[b] == ' ' || out[b] == '.')) ++b;
  out = out.substr(b);
  if (out.size() > 80) out.resize(80);
  return out.empty() ? std::string("Effect") : out;
}

std::string EffectPresetText(const EffectPreset& p) {
  std::ostringstream o;
  o << "KernAmp effect preset 1\n";
  std::string nm = p.name;
  for (auto& c : nm) if (c == '\n' || c == '\r') c = ' ';
  o << "name=" << nm << "\n";
  o << "type=" << p.type << "\n";
  for (const auto& v : p.values) o << "v=" << v.first << ":" << v.second << "\n";
  return o.str();
}

bool ParseEffectPreset(const std::string& text, EffectPreset& out) {
  std::istringstream in(text);
  std::string line;
  if (!std::getline(in, line)) return false;
  while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
  if (line != "KernAmp effect preset 1") return false;
  EffectPreset p;
  bool haveType = false;
  while (std::getline(in, line)) {
    while (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.compare(0, 5, "name=") == 0) p.name = line.substr(5);
    else if (line.compare(0, 5, "type=") == 0) { p.type = std::atoi(line.c_str() + 5); haveType = true; }
    else if (line.compare(0, 2, "v=") == 0) {
      const size_t c = line.find(':', 2);
      if (c == std::string::npos) continue;
      const int off = std::atoi(line.substr(2, c - 2).c_str()), v = std::atoi(line.c_str() + c + 1);
      if (off > 0 && v >= 0 && v <= kRawMax) p.values.emplace_back(off, v);
    }
  }
  if (!haveType || p.type <= 0) return false;
  out = std::move(p);
  return true;
}

std::string EffectPresetDir(const std::string& rigLocations, const std::string& currentRigPath, const std::string& fallback) {
  std::string first;
  {
    std::string cur;
    for (char c : rigLocations + "|") {
      if (c == '|') { if (first.empty() && !cur.empty()) first = cur; cur.clear(); }
      else cur += c;
    }
  }
  if (!first.empty()) return first + "/Effect Presets";
  const bool file = !currentRigPath.empty() && currentRigPath.compare(0, 8, "preview:") != 0 && currentRigPath.compare(0, 5, "perf:") != 0;
  if (file) {
    const size_t s = currentRigPath.find_last_of("\\/");
    if (s != std::string::npos) return currentRigPath.substr(0, s) + "/Effect Presets";
  }
  return fallback.empty() ? std::string("Effect Presets") : fallback + "/Effect Presets";
}

std::string SaveEffectPreset(const std::string& dir, EffectPreset& p) {
  if (dir.empty() || p.type <= 0) return {};
  std::error_code ec;
  fs::create_directories(dir, ec);
  const std::string stem = SafePresetName(p.name);
  std::string path = dir + "/" + stem + ".kfx";
  for (int n = 2; fs::exists(path, ec) && n < 1000; ++n) path = dir + "/" + stem + " " + std::to_string(n) + ".kfx";
  std::ofstream f(path, std::ios::binary);
  if (!f) return {};
  f << EffectPresetText(p);
  f.close();
  if (!f) return {};
  p.file = path;
  return path;
}

std::vector<EffectPreset> ListEffectPresets(const std::string& dir) {
  std::vector<EffectPreset> out;
  std::error_code ec;
  if (dir.empty() || !fs::is_directory(dir, ec)) return out;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    if (!e.is_regular_file() || e.path().extension() != ".kfx") continue;
    std::ifstream f(e.path(), std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    EffectPreset p;
    if (!ParseEffectPreset(ss.str(), p)) continue;
    p.file = e.path().string();
    if (p.name.empty()) p.name = e.path().stem().string();
    out.push_back(std::move(p));
  }
  std::sort(out.begin(), out.end(), [](const EffectPreset& a, const EffectPreset& b) {
    const std::string la = lowerS(a.name), lb = lowerS(b.name);
    return la != lb ? la < lb : a.file < b.file;
  });
  return out;
}

bool DeleteEffectPreset(const std::string& file) {
  std::error_code ec;
  if (fs::path(file).extension() != ".kfx") return false;
  return fs::remove(file, ec);
}

// ---- knobs -------------------------------------------------------------------------------------------------------

KnobArc ComputeKnobArc(int v, int minV, int maxV, int center) {
  KnobArc a;
  const float range = (float)std::max(1, maxV - minV);
  auto pos = [&](int x) { return std::max(0.f, std::min(1.f, (float)(x - minV) / range)); };
  a.bipolar = center > minV && center < maxV;
  a.a0 = a.bipolar ? pos(center) : 0.f;
  a.a1 = pos(v);
  return a;
}

int DragValue(int start, float dyUp, bool fine, int minV, int maxV) {
  const double range = (double)(maxV - minV);
  const double d = (double)dyUp / 200.0 * range * (fine ? 0.1 : 1.0);
  return std::max(minV, std::min(maxV, (int)std::lround((double)start + d)));
}

static int stepSize(bool fine, int minV, int maxV) {
  const int step = std::max(1, (maxV - minV) / 100);
  return fine ? std::max(1, step / 10) : step;
}
int WheelValue(int v, int dir, bool fine, int minV, int maxV) {
  return std::max(minV, std::min(maxV, v + (dir >= 0 ? 1 : -1) * stepSize(fine, minV, maxV)));
}
int KeyValue(int v, int dir, bool fine, int minV, int maxV) { return WheelValue(v, dir, fine, minV, maxV); }

int ControlsPerPage(const CRect& body) {
  const int cols = std::max(1, (int)std::floor(body.w() / kCellW));
  const int rows = std::max(1, (int)std::floor(body.h() / kCellH));
  return cols * rows;
}

std::vector<ControlCell> LayoutControls(const CRect& body, int n) {
  std::vector<ControlCell> out;
  const int cols = std::max(1, (int)std::floor(body.w() / kCellW));
  for (int i = 0; i < n; ++i) {
    const int c = i % cols, r = i / cols;
    ControlCell cell;
    cell.r = {body.l + c * kCellW, body.t + r * kCellH, body.l + (c + 1) * kCellW, body.t + (r + 1) * kCellH};
    cell.label = {cell.r.l + 2.f, cell.r.t + 2.f, cell.r.r - 2.f, cell.r.t + 18.f};
    cell.body = {cell.r.cx() - 20.f, cell.r.t + 22.f, cell.r.cx() + 20.f, cell.r.t + 62.f};
    cell.value = {cell.r.cx() - 32.f, cell.r.t + 68.f, cell.r.cx() + 32.f, cell.r.t + 90.f};
    out.push_back(cell);
  }
  return out;
}

int StepRow(int cur, int dir, int count) {
  if (count <= 0) return -1;
  if (cur < 0 || cur >= count) return dir >= 0 ? 0 : count - 1;
  return ((cur + (dir >= 0 ? 1 : -1)) % count + count) % count;
}

}  // namespace kernamp
