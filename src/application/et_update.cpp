#include "et_update.hpp"
#include <charconv>

namespace et {
namespace {
constexpr std::string_view origin="https://github.com";
constexpr std::string_view latest="/releases/latest";
char lower(char c) { return c>='A' && c<='Z' ? char(c-'A'+'a') : c; }
bool equalsIgnoreCase(std::string_view a,std::string_view b) {
    if (a.size()!=b.size()) return false;
    for (size_t i=0;i<a.size();++i) if (lower(a[i])!=lower(b[i])) return false;
    return true;
}
bool alnum(char c) { return (c>='0' && c<='9') || (lower(c)>='a' && lower(c)<='z'); }
}

std::optional<ReleaseVersion> parseReleaseVersion(std::string_view tag) {
    if (tag.starts_with('v')) tag.remove_prefix(1);
    ReleaseVersion version{};
    for (size_t i=0;i<version.size();++i) {
        const auto dot=tag.find('.');
        if ((dot==tag.npos)!=(i==version.size()-1)) return {};
        const auto part=tag.substr(0,dot);
        if (part.empty() || (part.size()>1 && part[0]=='0')) return {};
        const auto end=part.data()+part.size();
        const auto parsed=std::from_chars(part.data(),end,version[i]);
        if (parsed.ec!=std::errc{} || parsed.ptr!=end) return {};
        if (dot!=tag.npos) tag.remove_prefix(dot+1);
    }
    return version;
}

std::optional<std::string> parseReleaseRepo(std::string_view input) {
    if (input.starts_with("\xef\xbb\xbf")) input.remove_prefix(3);
    constexpr std::string_view ws=" \t\r\n";
    auto first=input.find_first_not_of(ws);
    if (first==input.npos) return {};
    input=input.substr(first,input.find_last_not_of(ws)-first+1);
    if (input.starts_with("https://github.com/")) {
        input.remove_prefix(origin.size()+1);
        if (input.ends_with(latest)) input.remove_suffix(latest.size());
        else if (input.ends_with("/releases")) input.remove_suffix(9);
    }
    if (input.ends_with(".git")) input.remove_suffix(4);
    const auto slash=input.find('/');
    if (slash==input.npos || slash==0 || slash>39 || input.size()-slash-1>100) return {};
    const auto owner=input.substr(0,slash), repo=input.substr(slash+1);
    if (repo.empty() || repo=="." || repo==".." || !alnum(owner.front()) || !alnum(owner.back())) return {};
    for (auto c:owner) if (!alnum(c) && c!='-') return {};
    for (auto c:repo) if (!alnum(c) && c!='-' && c!='_' && c!='.') return {};
    return std::string(input);
}

std::string latestReleasePath(std::string_view repo) {
    const auto normalized=parseReleaseRepo(repo);
    if (!normalized) return {};
    std::string result="/";
    return result.append(*normalized).append(latest);
}

std::string latestReleaseUrl(std::string_view repo) {
    auto path=latestReleasePath(repo);
    return path.empty() ? path : std::string(origin)+path;
}

std::optional<ReleaseTarget> releaseFromRedirect(std::string_view repo,std::string_view location) {
    const auto normalized=parseReleaseRepo(repo);
    if (!normalized) return {};
    if (location.starts_with("https://github.com/")) location.remove_prefix(origin.size());
    const auto prefix="/"+*normalized+"/releases/tag/";
    if (location.size()<=prefix.size() || !equalsIgnoreCase(location.substr(0,prefix.size()),prefix)) return {};
    const auto tag=location.substr(prefix.size());
    const auto version=parseReleaseVersion(tag);
    if (!version) return {};
    return ReleaseTarget{*version,std::string(tag),std::string(origin)+prefix+std::string(tag)};
}
} // namespace et
