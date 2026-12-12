// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// RigLibrary: the folder tree behind the Rig Manager view's left-hand "Locations" pane, the way the
// Kemper Rig Manager lists its library (a location with folders under it; one click on a folder shows its rigs).
// A location is a folder on disk: the factory rigs "Import kaos.bin..." wrote (<fwDir>/Rigs), plus any folders
// the user added. Pure std::filesystem, no iPlug2 -- unit-tested without firmware (tests/rig_library_test.cpp).
#pragma once

#include <string>
#include <vector>

namespace kernamp {

struct LibraryLocation {
  std::string label;       // shown in the tree
  std::string path;        // folder on disk
  bool factory = false;    // the factory rigs of the imported update (cannot be removed from the list)
  bool removable = false;  // a folder the user added
  bool ir = false;         // an impulse-response location: its files are .wav (2026-12-11), not rigs
};

struct LibraryNode {
  std::string label;       // the folder's name (a location: its label)
  std::string path;
  int depth = 0;           // 0 = a location, 1.. = folders below it
  int rigs = 0;            // .kipr / .krig files directly in this folder
  bool location = false;
  bool factory = false;
  bool removable = false;
  bool ir = false;         // an impulse-response folder: `rigs` counts its .wav files
  // Round D2 (2026-12-12): the rows the view adds itself between the rig folders and the impulse responses. section 0 = a folder
  // (or a plain heading when the path is empty); 1 = the AMPLIFIERS section's rows, 2 = the CABINETS section's rows. `group` is
  // the manufacturer / speaker a row filters by ("" = the whole section); `head` marks the section's own heading row, `label`
  // rows (such as "By manufacturer") are not clickable. `rigs` is the number of entries.
  int section = 0;
  std::string group;
  bool head = false, caption = false;
};

// The tree, flattened in display order: each location, then its folders (alphabetical, depth first). Skips hidden
// folders and the ones a rig folder keeps for itself (Trash, Snapshots, Performances, Segments). A location that
// does not exist is still listed (rigs = 0) so the user sees it and can remove it. `maxDepth` stops runaway trees.
std::vector<LibraryNode> ScanLibrary(const std::vector<LibraryLocation>& locations, int maxDepth = 8);

// Rig files (.kipr / .krig) directly in `dir`.
int CountRigFiles(const std::string& dir);
// Impulse responses (.wav) directly in `dir`, and their paths sorted by name (case-insensitive).
int CountIrFiles(const std::string& dir);
std::vector<std::string> ListIrFiles(const std::string& dir);
// the rig files (.kipr / .krig) directly in `dir`, sorted by name (the library search across folders, 2026-12-11)
std::vector<std::string> ListRigFiles(const std::string& dir);

// Added locations are stored as one string: paths joined by '|' (a path never holds one on any platform
// this runs on). Split drops empty parts; Add normalises (no trailing separator), ignores duplicates and
// returns whether the list changed; Remove returns whether something was removed.
std::vector<std::string> SplitLocations(const std::string& joined);
std::string JoinLocations(const std::vector<std::string>& paths);
bool AddLocation(std::vector<std::string>& paths, const std::string& path);
bool RemoveLocation(std::vector<std::string>& paths, const std::string& path);

// The label for a location folder: its own name, or "<parent>/<name>" when that name would be too bare (e.g. "Rigs").
std::string LocationLabel(const std::string& path);

}  // namespace kernamp
