#include "application/et_update.hpp"
#include "test_util.hpp"

using namespace et;

static void test_numeric_release_tags() {
    CHECK(parseReleaseVersion("v0.10.0") > parseReleaseVersion("0.9.9"));
    CHECK_EQ(parseReleaseVersion("v2.0.1"),parseReleaseVersion("2.0.1"));
    for (auto s:{"", "v1", "1.2.3.4", "1.2.3-beta", "1.2.3+meta", "01.2.3", "42949672960.0.0", "1.-2.0"})
        CHECK(!parseReleaseVersion(s));
}

static void test_repository() {
    CHECK_EQ(parseReleaseRepo(" Acme/EdgeTasks.git\r\n"),std::optional<std::string>("Acme/EdgeTasks"));
    CHECK_EQ(parseReleaseRepo("https://github.com/Acme/EdgeTasks/releases/latest"),std::optional<std::string>("Acme/EdgeTasks"));
    for (auto s:{"", "a/..", "a/b/extra", "a//b", "a\\b", "https://github.com.evil.test/a/b", "a/b?x=1", "a/%2E", "a/b\nfoo"}) CHECK(!parseReleaseRepo(s));
}

static void test_release_redirect() {
    auto release=releaseFromRedirect("Acme/EdgeTasks","https://github.com/acme/edgetasks/releases/tag/v0.2.0");
    CHECK(release && release->tag=="v0.2.0" && release->url=="https://github.com/Acme/EdgeTasks/releases/tag/v0.2.0");
    CHECK(releaseFromRedirect("Acme/EdgeTasks","/Acme/EdgeTasks/releases/tag/0.2.0"));
    for (auto s:{"https://elsewhere.example/Acme/EdgeTasks/releases/tag/v0.2.0", "https://github.com@elsewhere.example/Acme/EdgeTasks/releases/tag/v0.2.0", "//elsewhere.example/Acme/EdgeTasks/releases/tag/v0.2.0", "/Acme/Other/releases/tag/v0.2.0", "/Acme/EdgeTasks/releases", "/Acme/EdgeTasks/releases/tag/v0.2.0?redirect=x", "/Acme/EdgeTasks/releases/tag/v0.2.0-beta"})
        CHECK(!releaseFromRedirect("Acme/EdgeTasks",s));
    CHECK(latestReleaseUrl("../bad").empty());
}

int main() {
    RUN(test_numeric_release_tags);
    RUN(test_repository);
    RUN(test_release_redirect);
    return report("update");
}
