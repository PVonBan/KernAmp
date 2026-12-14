// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
//
// UpdateCheck (2026-12-14, owner: "a version number in the top left corner and an option to check for updates"):
// asks GitHub which release of KernAmp is the latest and compares it with this build's version. It runs only when
// the user asks (the version label's menu: "Check for updates"); nothing is sent at start-up and nothing is
// downloaded or installed -- when a newer release exists the menu offers to open its page in the browser.
//
// The request goes through the system's curl (macOS /usr/bin/curl, Windows 10+ curl.exe), run on a worker thread:
// the plug-in then needs no TLS library of its own. The URL is a constant, and no user text reaches the command line.
// The parsing and the version comparison (ParseVersion, CompareVersions, ParseRelease) have no I/O; update_check_test covers them.
#pragma once

#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace kernamp {

// "0.2.1", "v0.2.1", "V0.2.1-beta" -> {0,2,1}. False if it does not start with MAJOR.MINOR[.PATCH].
bool ParseVersion(const std::string& s, int out[3]);
// <0: a older than b, 0: equal (or not comparable), >0: a newer than b. Pre-release suffixes are ignored.
int CompareVersions(const std::string& a, const std::string& b);

struct ReleaseInfo {
  std::string tag;          // "v0.2.1"
  std::string url;          // the release page
  std::string name;
  bool prerelease = false;
  bool valid = false;
};
// The fields of a GitHub "release" JSON object (api.github.com/repos/<owner>/<repo>/releases/latest). Not a general JSON parser: it
// reads the top-level string / bool members it needs and skips nested objects and arrays.
ReleaseInfo ParseRelease(const std::string& json);

enum class UpdateState { Idle, Checking, UpToDate, Available, NoRelease, Failed };

struct UpdateStatus {
  UpdateState state = UpdateState::Idle;
  std::string latest;       // "0.2.1" (Available / UpToDate)
  std::string url;          // where to download it
  std::string error;        // Failed: what went wrong, one line
  std::string text() const; // one line for a menu or the status line
};

// Pure: the status for a finished request (HTTP status + body) against the running version.
UpdateStatus EvaluateResponse(int httpStatus, const std::string& body, const std::string& running);

class UpdateChecker {
 public:
  explicit UpdateChecker(std::string runningVersion, std::string repo = "PVonBan/KernAmp");
  ~UpdateChecker();   // waits for a request still running (at most about 8 s): the code of a detached thread could be unloaded under it
  void Start();                      // does nothing while a check is running
  UpdateStatus Status() const;
  std::string ReleasesPage() const;  // https://github.com/<repo>/releases
  const std::string& Running() const { return m_running; }

 private:
  struct Shared {
    std::mutex mu;
    UpdateStatus status;
  };
  static void Run(std::shared_ptr<Shared> sh, std::string repo, std::string running);
  std::string m_running, m_repo;
  std::shared_ptr<Shared> m_sh = std::make_shared<Shared>();
  std::thread m_thread;
};

}  // namespace kernamp
