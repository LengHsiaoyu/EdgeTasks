#include "et_unicode.hpp"
#include "et_unicode_data.hpp"
#include <algorithm>
#include <cstring>

namespace et {
namespace {

constexpr uint32_t kLSurrogateLo = 0xD800, kLSurrogateHi = 0xDFFF;
constexpr uint32_t kSBase = 0xAC00, kSCount = 11172;
constexpr uint32_t kLBase = 0x1100, kLCount = 19;
constexpr uint32_t kVBase = 0x1161, kVCount = 21;
constexpr uint32_t kTBase = 0x11A7, kTCount = 28;

bool isHangulSyllable(uint32_t cp) { return cp >= kSBase && cp < kSBase + kSCount; }

const DecompEntry* findDecomp(uint32_t cp) {
    const DecompEntry* b = kDecomps;
    const DecompEntry* e = kDecomps + kDecompCount;
    auto it = std::lower_bound(b, e, cp, [](const DecompEntry& x, uint32_t v) { return x.cp < v; });
    return (it != e && it->cp == cp) ? it : nullptr;
}

uint32_t findComposition(uint32_t a, uint32_t b) {
    const CompEntry* b0 = kCompositions;
    const CompEntry* e = kCompositions + kCompCount;
    auto it = std::lower_bound(b0, e, std::make_tuple(a, b),
        [](const CompEntry& x, std::tuple<uint32_t, uint32_t> v) {
            return std::tie(x.a, x.b) < v;
        });
    return (it != e && it->a == a && it->b == b) ? it->cp : 0;
}

// Hangul 分解: LV 或 LVT
bool hangulDecompose(uint32_t cp, uint32_t& l, uint32_t& v, uint32_t& t) {
    if (!isHangulSyllable(cp)) return false;
    uint32_t s = cp - kSBase;
    l = kLBase + s / (kVCount * kTCount);
    v = kVBase + (s % (kVCount * kTCount)) / kTCount;
    t = s % kTCount;
    if (t) t += kTBase;
    return true;
}

void decomposeInto(std::vector<uint32_t>& out, uint32_t cp) {
    // 递归规范分解(先序展开)
    uint32_t l, v, t;
    if (hangulDecompose(cp, l, v, t)) {
        out.push_back(l);
        out.push_back(v);
        if (t) out.push_back(t);
        return;
    }
    const DecompEntry* d = findDecomp(cp);
    if (!d) { out.push_back(cp); return; }
    for (uint16_t i = 0; i < d->len; i++)
        decomposeInto(out, kDecompSeq[d->start + i]);
}

bool isWsCp(uint32_t cp) {
    const uint32_t* b = kWhitespace;
    const uint32_t* e = kWhitespace + kWhitespaceCount;
    return std::binary_search(b, e, cp);
}

}  // namespace

bool utf8Decode(std::string_view s, std::vector<uint32_t>& out) {
    out.clear();
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c0 = (unsigned char)s[i];
        uint32_t cp; int len;
        if (c0 < 0x80) { cp = c0; len = 1; }
        else if ((c0 & 0xE0) == 0xC0) { cp = c0 & 0x1F; len = 2; }
        else if ((c0 & 0xF0) == 0xE0) { cp = c0 & 0x0F; len = 3; }
        else if ((c0 & 0xF8) == 0xF0) { cp = c0 & 0x07; len = 4; }
        else return false;
        if (i + (size_t)len > n) return false;
        for (int k = 1; k < len; k++) {
            unsigned char cc = (unsigned char)s[i + k];
            if ((cc & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (cc & 0x3F);
        }
        // 过长编码检查
        if (len == 2 && cp < 0x80) return false;
        if (len == 3 && cp < 0x800) return false;
        if (len == 4 && cp < 0x10000) return false;
        if (cp > 0x10FFFF) return false;
        if (cp >= kLSurrogateLo && cp <= kLSurrogateHi) return false;
        out.push_back(cp);
        i += len;
    }
    return true;
}

bool utf8EncodeCp(uint32_t cp, std::string& out) {
    if (cp > 0x10FFFF || (cp >= kLSurrogateLo && cp <= kLSurrogateHi)) return false;
    if (cp < 0x80) { out.push_back((char)cp); return true; }
    if (cp < 0x800) {
        out.push_back((char)(0xC0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
        return true;
    }
    if (cp < 0x10000) {
        out.push_back((char)(0xE0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
        return true;
    }
    out.push_back((char)(0xF0 | (cp >> 18)));
    out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back((char)(0x80 | (cp & 0x3F)));
    return true;
}

std::string utf8Encode(std::span<const uint32_t> cps) {
    std::string s;
    for (uint32_t cp : cps) utf8EncodeCp(cp, s);
    return s;
}

uint32_t combiningClass(uint32_t cp) {
    if (isHangulSyllable(cp)) return 0;
    const CombEntry* b = kCombClasses;
    const CombEntry* e = kCombClasses + kCombCount;
    auto it = std::lower_bound(b, e, cp, [](const CombEntry& x, uint32_t v) { return x.cp < v; });
    return (it != e && it->cp == cp) ? it->cls : 0;
}

static void canonicalOrder(std::vector<uint32_t>& seq) {
    // 稳定插入排序: 相邻非零组合类逆序则交换
    size_t n = seq.size();
    for (size_t i = 1; i < n; i++) {
        uint32_t c = combiningClass(seq[i]);
        if (c == 0) continue;
        size_t j = i;
        while (j > 0 && combiningClass(seq[j - 1]) > c) {
            std::swap(seq[j - 1], seq[j]);
            j--;
        }
    }
}

static std::vector<uint32_t> composeSeq(const std::vector<uint32_t>& nfd) {
    std::vector<uint32_t> res;
    res.reserve(nfd.size());
    for (uint32_t cp : nfd) {
        uint32_t cc = combiningClass(cp);
        if (cc == 0) {
            bool done = false;
            if (!res.empty()) {
                uint32_t last = res.back();
                if (combiningClass(last) == 0) {
                    // Hangul L+V (jamo 的 ccc 为 0, 走 starter 分支)
                    if (last >= kLBase && last < kLBase + kLCount &&
                        cp >= kVBase && cp < kVBase + kVCount) {
                        res.back() = kSBase + ((last - kLBase) * kVCount + (cp - kVBase)) * kTCount;
                        done = true;
                    } else if (last >= kSBase && last < kSBase + kSCount &&
                               (last - kSBase) % kTCount == 0 &&
                               cp >= kTBase && cp < kTBase + kTCount) {
                        res.back() = last + (cp - kTBase);   // LV + T -> LVT
                        done = true;
                    } else if (uint32_t m = findComposition(last, cp)) {
                        res.back() = m; done = true;
                    }
                }
            }
            if (!done) res.push_back(cp);
        } else {
            // 向前扫描找可合成起点; 被同类或更大组合类阻挡则停止
            size_t i = res.size();
            uint32_t starter = 0;
            size_t idx = SIZE_MAX;
            bool blocked = false;
            while (i > 0) {
                i--;
                uint32_t tc = combiningClass(res[i]);
                if (tc > cc) { blocked = true; break; }
                if (tc == cc && tc != 0) { blocked = true; break; }
                if (tc == 0) { starter = res[i]; idx = i; break; }
            }
            if (blocked || idx == SIZE_MAX) { res.push_back(cp); continue; }
            uint32_t comp = 0;
            // Hangul: L+V -> LV (V 是非起始符, 合成发生在这里)
            if (starter >= kLBase && starter < kLBase + kLCount &&
                cp >= kVBase && cp < kVBase + kVCount) {
                comp = kSBase + ((starter - kLBase) * kVCount + (cp - kVBase)) * kTCount;
            } else if (starter >= kSBase && starter < kSBase + kSCount) {
                uint32_t s = starter - kSBase;
                if (s % kTCount == 0 && cp >= kTBase && cp < kTBase + kTCount) {
                    comp = starter + (cp - kTBase);
                }
            }
            if (!comp) comp = findComposition(starter, cp);
            if (comp) res[idx] = comp; else res.push_back(cp);
        }
    }
    return res;
}

std::string nfc(std::string_view utf8) {
    std::vector<uint32_t> cps;
    if (!utf8Decode(utf8, cps)) return std::string(utf8);
    std::vector<uint32_t> nfd;
    nfd.reserve(cps.size());
    for (uint32_t cp : cps) decomposeInto(nfd, cp);
    canonicalOrder(nfd);
    std::vector<uint32_t> composed = composeSeq(nfd);
    return utf8Encode(std::span<const uint32_t>(composed));
}

bool isNfc(std::string_view utf8) { return nfc(utf8) == std::string(utf8); }

size_t scalarCount(std::string_view utf8) {
    std::vector<uint32_t> cps;
    if (!utf8Decode(utf8, cps)) return SIZE_MAX;
    return cps.size();
}

std::string trimUnicode(std::string_view s) {
    std::vector<uint32_t> cps;
    if (!utf8Decode(s, cps)) return std::string(s);
    size_t b = 0, e = cps.size();
    while (b < e && isWsCp(cps[b])) b++;
    while (e > b && isWsCp(cps[e - 1])) e--;
    return utf8Encode(std::span<const uint32_t>(cps.data() + b, cps.data() + e));
}

bool hasControlOrLineBreak(std::string_view utf8) {
    std::vector<uint32_t> cps;
    if (!utf8Decode(utf8, cps)) return true;
    for (uint32_t cp : cps) {
        if (cp == 0) return true;
        if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F)) return true;  // Cc
        if (cp == 0x2028 || cp == 0x2029) return true;             // Zl/Zp
    }
    return false;
}

bool hasNewline(std::string_view utf8) {
    std::vector<uint32_t> cps;
    if (!utf8Decode(utf8, cps)) return true;
    for (uint32_t cp : cps)
        if (cp == 0x0A || cp == 0x0D || cp == 0x2028 || cp == 0x2029) return true;
    return false;
}

std::string caseFoldUtf8(std::string_view s) {
    std::string r; r.reserve(s.size());
    for (char ch : s) r.push_back((ch >= 'A' && ch <= 'Z') ? char(ch - 'A' + 'a') : ch);
    return r;
}

}  // namespace et
