// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// PartLibrary (round D2, 2026-12-12): the library's Amplifiers and Cabinets sections. Every rig in the library folders has an amp
// part and a cabinet part (ComposeRig splits them); here they are gathered into one entry per distinct profile -- two rigs with the
// same profile blob are one entry that says "Used in: n rigs". An entry keeps the first rig that has it: using the entry means
// RackEngine::UseRigPart(entry.rigPath, amp). Pure std (no iPlug2, no firmware): the rig reading is a callback, so
// tests/part_library_test.cpp runs with synthetic rigs.
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace kernamp {

// What one rig tells about one of its parts (the plug-in fills it from the rig file's strings; the test makes it up).
struct PartFields {
  std::string digest;        // RigPartDigest(file, part); "" = this rig has no such profile (skipped)
  std::string name;          // the part's name tag ("Stack/Amp/NameTag" / "Stack/Cabinet/NameTag")
  std::string manufacturer;  // amp: string 0x15, cabinet: 0x25
  std::string model;         // amp: 0x18, cabinet: 0x2A
  std::string speaker;       // cabinet: speaker model (0x2D), "" for an amp
  std::string profiledBy;    // the rig's author tag
  int gain = -1;             // Stack/Amp/Gain, 0..16383 (-1 = unknown); amps only
  int category = 0;          // Patch/Category1 of the rig: 1 guitar, 2 bass, 3 acoustic
};

struct PartEntry {
  bool amp = true;
  std::string key;           // the digest
  std::string name, manufacturer, model, speaker, profiledBy;
  int gain = -1, category = 0;
  std::string rigPath;       // the first rig that carries this profile (what "Use" applies)
  int usedIn = 0;            // rigs that carry it
};

// One entry per distinct digest, in the order the rigs list them first; `describe(path, fields)` returns false for a rig it cannot
// read. An empty name falls back to "manufacturer model", then to the rig's file name.
std::vector<PartEntry> GatherParts(const std::vector<std::string>& rigPaths, bool amp,
                                   const std::function<bool(const std::string& path, PartFields& out)>& describe);

// The filters of the Amplifiers section: 0 all, 1 Clean, 2 Crunch, 3 High Gain, 4 Bass. Gain thresholds (gain / 16383): Clean
// below 0.25, Crunch below 0.55, High Gain above; Bass = a rig of category 2 whatever its gain. An amp without a gain value only
// shows under "all". The Cabinets section has no gain: filters 1-3 show nothing there, 4 = bass rigs.
bool PartMatchesFilter(const PartEntry& e, int filter);

// The groups of "By manufacturer" (amps: manufacturer; cabinets: "By speaker": speaker model, else manufacturer), sorted by name
// without case; an entry without one is in "(unknown)".
std::string PartGroup(const PartEntry& e);
std::vector<std::string> PartGroups(const std::vector<PartEntry>& entries);

// Sorted by name without case, ties by model then key (the list order).
void SortParts(std::vector<PartEntry>& entries);

}  // namespace kernamp
