// KernAmp update check: the version comparison, the release JSON and the response handling. No network, no firmware, no iPlug2.
#include "panel/UpdateCheck.h"

#include <cstdio>
#include <string>

using namespace kernamp;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

int main() {
  int v[3];
  CHECK(ParseVersion("0.2.1", v) && v[0] == 0 && v[1] == 2 && v[2] == 1);
  CHECK(ParseVersion("v1.10.3-beta.1", v) && v[0] == 1 && v[1] == 10 && v[2] == 3);
  CHECK(ParseVersion("V0.3", v) && v[0] == 0 && v[1] == 3 && v[2] == 0);
  CHECK(!ParseVersion("", v) && !ParseVersion("latest", v) && !ParseVersion("7", v));
  CHECK(CompareVersions("0.2.1", "0.2.0") > 0);
  CHECK(CompareVersions("v0.2.0", "0.2.0") == 0);
  CHECK(CompareVersions("0.9.9", "0.10.0") < 0);          // numeric, not alphabetical
  CHECK(CompareVersions("1.0.0", "0.99.99") > 0);
  CHECK(CompareVersions("junk", "0.2.0") == 0);

  const std::string rel = R"({"url":"https://api.github.com/x","assets":[{"name":"a","tag_name":"nested"}],"tag_name":"v0.3.0","name":"KernAmp \"0.3.0\"","prerelease":false,"html_url":"https://github.com/PVonBan/KernAmp/releases/tag/v0.3.0","body":"x { y } [z]"})";
  const ReleaseInfo r = ParseRelease(rel);
  CHECK(r.valid && r.tag == "v0.3.0" && r.url == "https://github.com/PVonBan/KernAmp/releases/tag/v0.3.0");
  CHECK(r.name == "KernAmp \"0.3.0\"" && !r.prerelease);
  CHECK(!ParseRelease("").valid && !ParseRelease("[]").valid && !ParseRelease("{\"tag_name\":").valid && !ParseRelease("{\"a\":1}").valid);

  UpdateStatus s = EvaluateResponse(200, rel, "0.2.1");
  CHECK(s.state == UpdateState::Available && s.latest == "0.3.0" && !s.url.empty());
  CHECK(s.text() == "Update available: KernAmp 0.3.0");
  s = EvaluateResponse(200, rel, "0.3.0");
  CHECK(s.state == UpdateState::UpToDate);
  s = EvaluateResponse(200, rel, "0.4.0");                  // a build newer than the release: up to date, not "downgrade"
  CHECK(s.state == UpdateState::UpToDate);
  CHECK(EvaluateResponse(404, "{}", "0.2.1").state == UpdateState::NoRelease);
  CHECK(EvaluateResponse(403, "", "0.2.1").state == UpdateState::Failed);
  CHECK(EvaluateResponse(0, "", "0.2.1").state == UpdateState::Failed);
  CHECK(EvaluateResponse(0, "", "0.2.1").text().find("could not reach") != std::string::npos);
  CHECK(EvaluateResponse(200, "<html>", "0.2.1").state == UpdateState::Failed);
  CHECK(EvaluateResponse(500, "", "0.2.1").state == UpdateState::Failed);

  if (g_fail == 0) std::printf("update_check_test: all passed\n");
  return g_fail == 0 ? 0 : 1;
}
