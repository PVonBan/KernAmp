// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 KernAmp contributors. GPLv3 or later (see LICENSE).
#include "UpdateCheck.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace kernamp {

bool ParseVersion(const std::string& s, int out[3]) {
  size_t i = 0;
  if (i < s.size() && (s[i] == 'v' || s[i] == 'V')) ++i;
  int parts[3] = {0, 0, 0};
  int n = 0;
  while (n < 3) {
    if (i >= s.size() || !std::isdigit((unsigned char)s[i])) break;
    long v = 0;
    while (i < s.size() && std::isdigit((unsigned char)s[i])) { v = v * 10 + (s[i] - '0'); if (v > 100000) v = 100000; ++i; }
    parts[n++] = (int)v;
    if (i < s.size() && s[i] == '.' && n < 3) ++i; else break;
  }
  if (n < 2) return false;
  for (int k = 0; k < 3; ++k) out[k] = parts[k];
  return true;
}

int CompareVersions(const std::string& a, const std::string& b) {
  int x[3], y[3];
  if (!ParseVersion(a, x) || !ParseVersion(b, y)) return 0;
  for (int k = 0; k < 3; ++k) if (x[k] != y[k]) return x[k] < y[k] ? -1 : 1;
  return 0;
}

namespace {

void skipWs(const std::string& j, size_t& i) { while (i < j.size() && std::isspace((unsigned char)j[i])) ++i; }

// a JSON string starting at the opening quote; i ends after the closing quote
bool readString(const std::string& j, size_t& i, std::string& out) {
  out.clear();
  if (i >= j.size() || j[i] != '"') return false;
  ++i;
  while (i < j.size() && j[i] != '"') {
    char c = j[i++];
    if (c == '\\' && i < j.size()) {
      const char e = j[i++];
      switch (e) {
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        case 'r': out += '\r'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'u':   // keep ASCII, replace the rest (names and tags are ASCII in practice)
          if (i + 4 <= j.size()) {
            const long cp = std::strtol(j.substr(i, 4).c_str(), nullptr, 16);
            out += cp > 0 && cp < 128 ? (char)cp : '?';
            i += 4;
          }
          break;
        default: out += e; break;
      }
    } else out += c;
  }
  if (i >= j.size()) return false;
  ++i;
  return true;
}

// skip one JSON value (string, number, literal, object, array)
bool skipValue(const std::string& j, size_t& i) {
  skipWs(j, i);
  if (i >= j.size()) return false;
  if (j[i] == '"') { std::string t; return readString(j, i, t); }
  if (j[i] == '{' || j[i] == '[') {
    int depth = 0;
    while (i < j.size()) {
      if (j[i] == '"') { std::string t; if (!readString(j, i, t)) return false; continue; }
      if (j[i] == '{' || j[i] == '[') ++depth;
      else if (j[i] == '}' || j[i] == ']') { if (--depth == 0) { ++i; return true; } }
      ++i;
    }
    return false;
  }
  while (i < j.size() && j[i] != ',' && j[i] != '}' && j[i] != ']' && !std::isspace((unsigned char)j[i])) ++i;
  return true;
}

}  // namespace

ReleaseInfo ParseRelease(const std::string& j) {
  ReleaseInfo r;
  size_t i = 0;
  skipWs(j, i);
  if (i >= j.size() || j[i] != '{') return r;
  ++i;
  while (true) {
    skipWs(j, i);
    if (i >= j.size()) return ReleaseInfo();
    if (j[i] == '}') break;
    if (j[i] == ',') { ++i; continue; }
    std::string key;
    if (!readString(j, i, key)) return ReleaseInfo();
    skipWs(j, i);
    if (i >= j.size() || j[i] != ':') return ReleaseInfo();
    ++i;
    skipWs(j, i);
    if (key == "tag_name" || key == "html_url" || key == "name") {
      if (i < j.size() && j[i] == '"') {
        std::string v;
        if (!readString(j, i, v)) return ReleaseInfo();
        (key == "tag_name" ? r.tag : key == "html_url" ? r.url : r.name) = v;
        continue;
      }
    } else if (key == "prerelease") {
      r.prerelease = j.compare(i, 4, "true") == 0;
    }
    if (!skipValue(j, i)) return ReleaseInfo();
  }
  r.valid = !r.tag.empty();
  return r;
}

std::string UpdateStatus::text() const {
  switch (state) {
    case UpdateState::Idle: return "";
    case UpdateState::Checking: return "Checking for updates...";
    case UpdateState::UpToDate: return "KernAmp is up to date (" + latest + ")";
    case UpdateState::Available: return "Update available: KernAmp " + latest;
    case UpdateState::NoRelease: return "No release has been published yet";
    case UpdateState::Failed: return "Update check failed: " + error;
  }
  return "";
}

UpdateStatus EvaluateResponse(int httpStatus, const std::string& body, const std::string& running) {
  UpdateStatus s;
  if (httpStatus == 404) { s.state = UpdateState::NoRelease; return s; }
  if (httpStatus == 403 || httpStatus == 429) { s.state = UpdateState::Failed; s.error = "GitHub refused the request (rate limit), try again later"; return s; }
  if (httpStatus < 200 || httpStatus >= 300) {
    s.state = UpdateState::Failed;
    s.error = httpStatus == 0 ? "could not reach github.com" : "GitHub answered " + std::to_string(httpStatus);
    return s;
  }
  const ReleaseInfo r = ParseRelease(body);
  int v[3];
  if (!r.valid || !ParseVersion(r.tag, v)) { s.state = UpdateState::Failed; s.error = "the answer had no version"; return s; }
  s.latest = std::to_string(v[0]) + "." + std::to_string(v[1]) + "." + std::to_string(v[2]);
  s.url = r.url;
  s.state = CompareVersions(r.tag, running) > 0 ? UpdateState::Available : UpdateState::UpToDate;
  return s;
}

UpdateChecker::UpdateChecker(std::string runningVersion, std::string repo) : m_running(std::move(runningVersion)), m_repo(std::move(repo)) {}

std::string UpdateChecker::ReleasesPage() const { return "https://github.com/" + m_repo + "/releases"; }

UpdateChecker::~UpdateChecker() { if (m_thread.joinable()) m_thread.join(); }

UpdateStatus UpdateChecker::Status() const { std::lock_guard<std::mutex> l(m_sh->mu); return m_sh->status; }

void UpdateChecker::Start() {
  {
    std::lock_guard<std::mutex> l(m_sh->mu);
    if (m_sh->status.state == UpdateState::Checking) return;
    m_sh->status = UpdateStatus();
    m_sh->status.state = UpdateState::Checking;
  }
  if (m_thread.joinable()) m_thread.join();   // the previous request is over (its state was not Checking)
  m_thread = std::thread(&UpdateChecker::Run, m_sh, m_repo, m_running);
}

void UpdateChecker::Run(std::shared_ptr<Shared> sh, std::string repo, std::string running) {
  // curl prints the body, then a new line and the HTTP status. Everything in the command line is a constant of this file.
#ifdef _WIN32
  const std::string curl = "curl.exe";
#else
  const std::string curl = "curl";
#endif
  const std::string cmd = curl + " -sSL --connect-timeout 5 --max-time 8 -H \"Accept: application/vnd.github+json\" -H \"User-Agent: KernAmp\" -w \"\\n%{http_code}\" \"https://api.github.com/repos/" +
                          repo + "/releases/latest\"" +
#ifdef _WIN32
                          " 2>nul";
#else
                          " 2>/dev/null";
#endif
  std::string out;
#ifdef _WIN32
  FILE* p = _popen(cmd.c_str(), "r");
#else
  FILE* p = popen(cmd.c_str(), "r");
#endif
  if (p) {
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, p)) > 0 && out.size() < (1u << 20)) out.append(buf, n);
#ifdef _WIN32
    _pclose(p);
#else
    pclose(p);
#endif
  }
  int status = 0;
  std::string body = out;
  const size_t nl = out.rfind('\n');
  if (nl != std::string::npos) { status = std::atoi(out.c_str() + nl + 1); body = out.substr(0, nl); }
  UpdateStatus s = EvaluateResponse(status, body, running);
  std::lock_guard<std::mutex> l(sh->mu);
  sh->status = s;
}

}  // namespace kernamp
