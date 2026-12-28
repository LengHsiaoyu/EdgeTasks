#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""从本地 Python unicodedata 生成 EdgeTasks 域层 Unicode 规范化数据表。

产物:
  src/domain/et_unicode_data.hpp  -- 规范分解表 / 组合类别 / 合成对 / 空白集
  tests/nfc_vectors.hpp           -- 与 Python unicodedata 交叉验证的测试向量

可复现: python tools/gen_unicode_tables.py
数据源: CPython unicodedata (Unicode 版本打印于 stdout), MIT/PSF 许可。
Unicode Character Database 本身按 Unicode Terms of Use 使用。
"""
import sys, unicodedata, random, struct

MAXCP = 0x110000
SUR_LO, SUR_HI = 0xD800, 0xDFFF

# Hangul 常量（算法处理，不进表）
S_BASE, S_COUNT = 0xAC00, 11172
L_BASE, L_COUNT = 0x1100, 19
V_BASE, V_COUNT = 0x1161, 21
T_BASE, T_COUNT = 0x11A7, 28

def is_hangul_syllable(cp):
    return S_BASE <= cp < S_BASE + S_COUNT

decomps = {}      # cp -> tuple(parts)  (canonical, len>=2, 非 Hangul)
comb_cls = {}     # cp -> class (非零, 非 Hangul 音节)
comps = {}        # (a,b) -> cp  (NFC 合成对, 排除非正常预组合)

for cp in range(MAXCP):
    if SUR_LO <= cp <= SUR_HI:
        continue
    ch = chr(cp)
    d = unicodedata.decomposition(ch)
    if d and '<' not in d:
        parts = tuple(int(x, 16) for x in d.split())
        if is_hangul_syllable(cp):
            continue  # 算法处理
        # NFC 的分解步包含单例规范分解 (如 U+0341->U+0301, U+212B->U+00C5)
        decomps[cp] = parts
        if len(parts) == 2:
            # 合成对: 仅当该 cp 自身处于 NFC 形式(非排除字符)
            if unicodedata.is_normalized('NFC', ch):
                comps[parts] = cp
    cc = unicodedata.combining(ch)
    if cc and not is_hangul_syllable(cp):
        comb_cls[cp] = cc

whitespace = sorted(
    cp for cp in range(MAXCP)
    if unicodedata.category(chr(cp)) in ('Zs', 'Zl', 'Zp')
    or cp in (0x0009, 0x000A, 0x000B, 0x000C, 0x000D, 0x0085)
)

def esc(bs):
    return ''.join('\\x%02x' % b for b in bs)

out = []
out.append('// 由 tools/gen_unicode_tables.py 自动生成，请勿手工编辑。')
out.append('// 数据源: CPython unicodedata, Unicode %s' % unicodedata.unidata_version)
out.append('#pragma once')
out.append('#include <cstdint>')
out.append('#include <cstddef>')
out.append('namespace et {')
out.append(f'inline constexpr int kUnicodeVersion = {unicodedata.unidata_version.replace(".", "")};')
out.append('struct DecompEntry { uint32_t cp; uint16_t start; uint16_t len; };')
out.append('struct CombEntry { uint32_t cp; uint8_t cls; };')
out.append('struct CompEntry { uint32_t a; uint32_t b; uint32_t cp; };')

# 展平分解序列
flat = []
dep_sorted = sorted(decomps.items())
out.append('inline constexpr uint32_t kDecompSeq[] = {')
for cp, parts in dep_sorted:
    for p in parts:
        out.append('0x%04x,' % p)
    out[-1] = out[-1][:-1]
    out[-1] += ',' if len(out) % 1 else ','
out.append('};')
out.append('inline constexpr DecompEntry kDecomps[] = {')
pos = 0
for cp, parts in dep_sorted:
    out.append('{0x%04x,%d,%d},' % (cp, pos, len(parts)))
    pos += len(parts)
out.append('};')

comb_sorted = sorted(comb_cls.items())
out.append('inline constexpr CombEntry kCombClasses[] = {')
for cp, cc in comb_sorted:
    out.append('{0x%04x,%d},' % (cp, cc))
out.append('};')

comp_sorted = sorted(comps.items())
out.append('inline constexpr CompEntry kCompositions[] = {')
for (a, b), cp in comp_sorted:
    out.append('{0x%04x,0x%04x,0x%04x},' % (a, b, cp))
out.append('};')

out.append('inline constexpr uint32_t kWhitespace[] = {')
for cp in whitespace:
    out.append('0x%04x,' % cp)
out[-1] = out[-1][:-1]
out.append('};')

out.append(f'inline constexpr size_t kDecompCount = {len(dep_sorted)};')
out.append(f'inline constexpr size_t kCombCount = {len(comb_sorted)};')
out.append(f'inline constexpr size_t kCompCount = {len(comp_sorted)};')
out.append(f'inline constexpr size_t kWhitespaceCount = {len(whitespace)};')
out.append('}  // namespace et')

with open('src/domain/et_unicode_data.hpp', 'w', encoding='utf-8') as f:
    f.write('\n'.join(out) + '\n')

# ---- 测试向量 ----
rng = random.Random(20261228)
vectors = []
# 1) 每个合成对: NFD 输入 -> NFC 输出
for (a, b), cp in comp_sorted:
    vectors.append((chr(a) + chr(b), chr(cp)))
# 2) Hangul 音节抽样
for _ in range(120):
    lv = rng.randrange(S_COUNT)
    syl = chr(S_BASE + lv)
    nfd = unicodedata.normalize('NFD', syl)
    vectors.append((nfd, syl))
# 3) 组合标记排序
for base in ('a', 'q', 'ĥ', '각'):
    marks = [c for c in comb_cls if comb_cls[c] > 200][:4]
    if marks:
        s = base + ''.join(chr(m) for m in reversed(marks))
        vectors.append((s, unicodedata.normalize('NFC', s)))
# 4) 随机混合
pool = [chr(cp) for cp in range(0x20, 0x2FF)] + list('你好世界实验室αβγ') + [chr(c) for c in list(comb_cls)[:80]]
for _ in range(150):
    s = ''.join(rng.choice(pool) for _ in range(rng.randrange(1, 8)))
    vectors.append((s, unicodedata.normalize('NFC', s)))

seen = set(); uv = []
for a, b in vectors:
    if (a, b) not in seen:
        seen.add((a, b)); uv.append((a, b))

with open('tests/nfc_vectors.hpp', 'w', encoding='utf-8') as f:
    f.write('// 自动生成: NFC 交叉验证向量 (Python unicodedata %s)\n' % unicodedata.unidata_version)
    f.write('#pragma once\nnamespace et {\nstruct NfcCase { const char* in; const char* want; };\n')
    f.write('inline constexpr NfcCase kNfcCases[] = {\n')
    for a, b in uv:
        f.write('{"%s","%s"},\n' % (esc(a.encode('utf-8')), esc(b.encode('utf-8'))))
    f.write('};\n')
    f.write(f'inline constexpr size_t kNfcCaseCount = {len(uv)};\n')
    f.write('}  // namespace et\n')

print('tables: decomp=%d comb=%d comp=%d ws=%d vectors=%d' %
      (len(dep_sorted), len(comb_sorted), len(comp_sorted), len(whitespace), len(uv)))
print('unicode', unicodedata.unidata_version)
