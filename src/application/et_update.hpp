#pragma once
#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace et {
using ReleaseVersion = std::array<unsigned, 3>;
std::optional<ReleaseVersion> parseReleaseVersion(std::string_view tag);
std::optional<std::string> parseReleaseRepo(std::string_view input);
std::string latestReleasePath(std::string_view repo);
std::string latestReleaseUrl(std::string_view repo);
struct ReleaseTarget {
    ReleaseVersion version;
    std::string tag;
    std::string url;
};
// Accept only an HTTPS (or same-origin relative) release tag for the configured repository.
std::optional<ReleaseTarget> releaseFromRedirect(std::string_view repo, std::string_view location);
}
