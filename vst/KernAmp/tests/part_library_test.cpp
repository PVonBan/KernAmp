// The library's Amplifiers / Cabinets sections (panel/PartLibrary + RigPartDigest in panel/Kipr.cpp), no firmware, no iPlug2:
// rigs made in memory and written to a scratch folder; one entry per distinct profile, "Used in" counts, filters, groups, order.
#include "panel/Kipr.h"
#include "panel/PartLibrary.h"
#include "panel/RigLibrary.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace kernamp;
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static void ev(Bytes& track, const Bytes& payload) { track.push_back(0); track.push_back(0xF0); track.push_back((uint8_t)payload.size()); track.insert(track.end(), payload.begin(), payload.end()); }
static Bytes hdr() { return {0x00, 0x20, 0x33, 0x02, 0x7F}; }
static Bytes str(int id, const std::string& s) {
  Bytes p = hdr(); p.push_back(0x03); p.push_back(0); p.push_back((uint8_t)(id >> 7)); p.push_back((uint8_t)(id & 0x7F));
  p.insert(p.end(), s.begin(), s.end()); p.push_back(0); p.push_back(0xF7);
  return p;
}
static Bytes params(int id, std::vector<int> v) {
  Bytes p = hdr(); p.push_back(0x02);
  p.push_back((uint8_t)(id >> 14)); p.push_back((uint8_t)((id >> 7) & 0x7F)); p.push_back((uint8_t)(id & 0x7F));
  for (int x : v) { p.push_back((uint8_t)(x >> 7)); p.push_back((uint8_t)(x & 0x7F)); }
  p.push_back(0xF7);
  return p;
}
static Bytes blob(int bank, uint8_t fill) {
  Bytes p = hdr(); p.push_back(0x04); p.push_back(0); p.push_back(0); p.push_back((uint8_t)bank); p.push_back(0); p.push_back(0);
  p.push_back(0); p.push_back(4);
  for (int i = 0; i < 4; ++i) p.push_back(fill);
  p.push_back(0xF7);
  return p;
}
static Bytes file(const Bytes& track) {
  Bytes f = {'K', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 1, 0, 96, 'K', 'T', 'r', 'k'};
  const uint32_t L = (uint32_t)track.size();
  for (int s : {24, 16, 8, 0}) f.push_back((uint8_t)(L >> s));
  f.insert(f.end(), track.begin(), track.end());
  return f;
}
// a rig: name, amp profile fill (0 = no amp), cabinet profile fill (0 = no cabinet)
static Bytes rig(const std::string& name, int amp, int cab, const std::string& ampName = "", const std::string& cabName = "") {
  Bytes t;
  ev(t, params(100, {1, 2}));   // a parameter block outside both parts, so the file parses
  ev(t, str(1, name));
  if (amp) { ev(t, str(0x10, ampName)); ev(t, str(0x15, "Maker" + std::to_string(amp))); ev(t, blob(0x11, (uint8_t)amp)); ev(t, blob(0x21, (uint8_t)(amp + 1))); }
  if (cab) { ev(t, str(0x20, cabName)); ev(t, blob(0x31, (uint8_t)cab)); }
  return file(t);
}

int main() {
  // ---- RigPartDigest: same profile = same digest, whatever else differs; different profile / no profile differ / empty
  const Bytes a1 = rig("One", 7, 40), a2 = rig("Another name", 7, 41), a3 = rig("Three", 9, 40), noCab = rig("NoCab", 7, 0), none = rig("None", 0, 0);
  CHECK(!RigPartDigest(a1, RigPart::Amp).empty() && RigPartDigest(a1, RigPart::Amp).size() == 16);
  CHECK(RigPartDigest(a1, RigPart::Amp) == RigPartDigest(a2, RigPart::Amp));          // same amp, another cabinet
  CHECK(RigPartDigest(a1, RigPart::Cabinet) != RigPartDigest(a2, RigPart::Cabinet));
  CHECK(RigPartDigest(a1, RigPart::Cabinet) == RigPartDigest(a3, RigPart::Cabinet));  // same cabinet, another amp
  CHECK(RigPartDigest(a1, RigPart::Amp) != RigPartDigest(a3, RigPart::Amp));
  CHECK(RigPartDigest(noCab, RigPart::Cabinet).empty() && RigPartDigest(none, RigPart::Amp).empty());
  CHECK(RigPartDigest(Bytes{1, 2, 3}, RigPart::Amp).empty());

  // ---- GatherParts over a scratch folder: one entry per distinct profile, first rig kept, used-in counted
  const fs::path dir = fs::temp_directory_path() / ("part_library_test_" + std::to_string(std::rand()));
  fs::create_directories(dir);
  auto put = [&](const char* n, const Bytes& b) { std::ofstream f(dir / n, std::ios::binary); f.write((const char*)b.data(), (std::streamsize)b.size()); };
  put("a1.kipr", a1); put("a2.kipr", a2); put("a3.kipr", a3); put("nocab.kipr", noCab); put("none.kipr", none);
  put("a4.kipr", rig("Four", 7, 42, "Fender Twin", "Twin Cab"));
  put("a5.kipr", rig("Five", 12, 43, "Marshall Plexi", "4x12"));
  const std::vector<std::string> paths = ListRigFiles(dir.string());
  CHECK(paths.size() == 7);
  auto describe = [&](bool amp) {
    return [amp](const std::string& p, PartFields& f) {
      std::ifstream in(p, std::ios::binary);
      Bytes b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      f.digest = RigPartDigest(b, amp ? RigPart::Amp : RigPart::Cabinet);
      KiprRig r; std::string err;
      if (!ParseKipr(b, r, err)) { std::printf("parse fail %s: %s\n", p.c_str(), err.c_str()); return false; }
      f.name = r.strings.count(amp ? 0x10 : 0x20) ? r.strings[amp ? 0x10 : 0x20] : "";
      f.manufacturer = r.strings.count(0x15) ? r.strings[0x15] : "";
      f.profiledBy = "me";
      f.gain = (int)(p.size() % 7) * 2000;
      f.category = p.find("a5") != std::string::npos ? 2 : 1;
      return true;
    };
  };
  std::vector<PartEntry> amps = GatherParts(paths, true, describe(true));
  // amps: profile 7 (a1, a2, a4, nocab) / 9 (a3) / 12 (a5); "none" has no amp
  CHECK(amps.size() == 3);
  size_t at7 = 99;
  for (size_t i = 0; i < amps.size(); ++i) if (amps[i].manufacturer == "Maker7") at7 = i;
  CHECK(at7 < amps.size() && amps[at7].usedIn == 4);
  CHECK(at7 < amps.size() && amps[at7].rigPath == paths[0]);                           // the first rig that has it (sorted: A1... a1.kipr)
  int total = 0;
  for (const auto& e : amps) total += e.usedIn;
  CHECK(total == 6);                                                                   // every rig with an amp counted once
  std::vector<PartEntry> cabs = GatherParts(paths, false, describe(false));
  // cabinets: 40 (a1, a3) / 41 (a2) / 42 (a4) / 43 (a5); nocab and none have none
  CHECK(cabs.size() == 4);
  total = 0;
  for (const auto& e : cabs) { total += e.usedIn; CHECK(!e.amp); }
  CHECK(total == 5);

  // a name falls back to manufacturer + model, then to the file name
  {
    PartFields f;
    auto d = [&](const std::string&, PartFields& out) { out = f; return true; };
    f.digest = "x1"; f.manufacturer = "Fender"; f.model = "Twin";
    auto e = GatherParts({"/lib/Some Rig.kipr"}, true, d);
    CHECK(e.size() == 1 && e[0].name == "Fender Twin");
    f.digest = "x2"; f.manufacturer.clear(); f.model.clear();
    e = GatherParts({"/lib/Some Rig.kipr"}, true, d);
    CHECK(e.size() == 1 && e[0].name == "Some Rig");
    f.digest = "";   // a rig without the part: skipped
    CHECK(GatherParts({"/lib/x.kipr"}, true, d).empty());
    CHECK(GatherParts({"/lib/x.kipr"}, true, [](const std::string&, PartFields&) { return false; }).empty());   // unreadable
  }

  // ---- filters (gain / 16383: Clean < 0.25 <= Crunch < 0.55 <= High Gain; Bass = rig category 2)
  {
    PartEntry e; e.amp = true; e.category = 1;
    e.gain = 1000;  CHECK(PartMatchesFilter(e, 0) && PartMatchesFilter(e, 1) && !PartMatchesFilter(e, 2) && !PartMatchesFilter(e, 3) && !PartMatchesFilter(e, 4));
    e.gain = 6000;  CHECK(!PartMatchesFilter(e, 1) && PartMatchesFilter(e, 2) && !PartMatchesFilter(e, 3));
    e.gain = 12000; CHECK(!PartMatchesFilter(e, 2) && PartMatchesFilter(e, 3));
    e.gain = -1;    CHECK(PartMatchesFilter(e, 0) && !PartMatchesFilter(e, 1) && !PartMatchesFilter(e, 3));
    e.gain = 12000; e.category = 2; CHECK(PartMatchesFilter(e, 4) && !PartMatchesFilter(e, 3));
    PartEntry c; c.amp = false; c.gain = 1000; c.category = 1;
    CHECK(PartMatchesFilter(c, 0) && !PartMatchesFilter(c, 1) && !PartMatchesFilter(c, 3));
    c.category = 2; CHECK(PartMatchesFilter(c, 4));
  }

  // ---- groups and order
  {
    std::vector<PartEntry> v(4);
    v[0].amp = v[1].amp = v[2].amp = true; v[3].amp = true;
    v[0].manufacturer = "marshall"; v[0].name = "b"; v[1].manufacturer = "Fender"; v[1].name = "a";
    v[2].manufacturer = "Marshall"; v[2].name = "C"; v[3].name = "d";
    const auto g = PartGroups(v);
    CHECK(g.size() == 3 && g[0] == "(unknown)" && g[1] == "Fender" && g[2] == "marshall");   // case-insensitive, one spelling each
    CHECK(PartGroup(v[3]) == "(unknown)");
    SortParts(v);
    CHECK(v[0].name == "a" && v[1].name == "b" && v[2].name == "C" && v[3].name == "d");
    PartEntry cab; cab.amp = false; cab.manufacturer = "Mesa"; cab.speaker = "V30";
    CHECK(PartGroup(cab) == "V30");
    cab.speaker.clear();
    CHECK(PartGroup(cab) == "Mesa");
  }

  fs::remove_all(dir);
  std::printf(g_fail ? "part_library_test: %d FAILED\n" : "part_library_test: all passed\n", g_fail);
  return g_fail ? 1 : 0;
}
