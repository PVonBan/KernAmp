// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
#include "PartLibrary.h"

#include <algorithm>
#include <map>
#include <set>

namespace kernamp {
namespace {
std::string lowerS(std::string s) {
  for (auto& c : s) c = (char)tolower((unsigned char)c);
  return s;
}
std::string stem(const std::string& p) {
  const size_t s = p.find_last_of("\\/");
  std::string n = s == std::string::npos ? p : p.substr(s + 1);
  const size_t d = n.find_last_of('.');
  return d == std::string::npos || d == 0 ? n : n.substr(0, d);
}
}  // namespace

std::vector<PartEntry> GatherParts(const std::vector<std::string>& rigPaths, bool amp,
                                   const std::function<bool(const std::string&, PartFields&)>& describe) {
  std::vector<PartEntry> out;
  std::map<std::string, size_t> at;
  for (const auto& p : rigPaths) {
    PartFields f;
    if (!describe || !describe(p, f) || f.digest.empty()) continue;
    auto it = at.find(f.digest);
    if (it != at.end()) { ++out[it->second].usedIn; continue; }
    PartEntry e;
    e.amp = amp;
    e.key = f.digest;
    e.manufacturer = f.manufacturer;
    e.model = f.model;
    e.speaker = f.speaker;
    e.profiledBy = f.profiledBy;
    e.gain = f.gain;
    e.category = f.category;
    e.name = !f.name.empty() ? f.name : !f.manufacturer.empty() || !f.model.empty()
                                           ? f.manufacturer + (f.manufacturer.empty() || f.model.empty() ? "" : " ") + f.model
                                           : stem(p);
    e.rigPath = p;
    e.usedIn = 1;
    at.emplace(f.digest, out.size());
    out.push_back(std::move(e));
  }
  return out;
}

bool PartMatchesFilter(const PartEntry& e, int filter) {
  if (filter <= 0) return true;
  if (filter == 4) return e.category == 2;
  if (!e.amp || e.gain < 0 || e.category == 2) return false;
  const double g = (double)e.gain / 16383.0;
  if (filter == 1) return g < 0.25;
  if (filter == 2) return g >= 0.25 && g < 0.55;
  if (filter == 3) return g >= 0.55;
  return false;
}

std::string PartGroup(const PartEntry& e) {
  const std::string& g = e.amp ? e.manufacturer : !e.speaker.empty() ? e.speaker : e.manufacturer;
  return g.empty() ? std::string("(unknown)") : g;
}

std::vector<std::string> PartGroups(const std::vector<PartEntry>& entries) {
  std::map<std::string, std::string> byLower;   // lower-case -> first spelling
  for (const auto& e : entries) byLower.emplace(lowerS(PartGroup(e)), PartGroup(e));
  std::vector<std::string> out;
  for (auto& kv : byLower) out.push_back(kv.second);
  return out;   // std::map keeps them sorted by the lower-case text
}

void SortParts(std::vector<PartEntry>& entries) {
  std::stable_sort(entries.begin(), entries.end(), [](const PartEntry& a, const PartEntry& b) {
    const std::string na = lowerS(a.name), nb = lowerS(b.name);
    if (na != nb) return na < nb;
    const std::string ma = lowerS(a.model), mb = lowerS(b.model);
    if (ma != mb) return ma < mb;
    return a.key < b.key;
  });
}

}  // namespace kernamp
