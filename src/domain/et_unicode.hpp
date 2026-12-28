#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace et {

// 严格 UTF-8 解码。拒绝: 过长编码、代理区(D800-DFFF)、>U+10FFFF、截断序列。
// U+0000 解码成功但由上层校验拒绝。失败返回 false。
bool utf8Decode(std::string_view s, std::vector<uint32_t>& out);

// 编码单个码点; 非法码点(代理区/>10FFFF)返回 false。
bool utf8EncodeCp(uint32_t cp, std::string& out);
std::string utf8Encode(std::span<const uint32_t> cps);

// NFC 规范化。输入必须是有效 UTF-8(否则原样返回)。
std::string nfc(std::string_view utf8);
bool isNfc(std::string_view utf8);

// Unicode 标量数(非法输入返回 npos)。
size_t scalarCount(std::string_view utf8);

// 去首尾 Unicode 空白(Zs/Zl/Zp/C0 09-0D/U+0085)。
std::string trimUnicode(std::string_view utf8);

// 是否含控制字符(Cc)、行分隔(Zl/Zp)或 U+0000。
bool hasControlOrLineBreak(std::string_view utf8);

// 是否含任何空白码点(用于标题禁换行的细化)。
bool hasNewline(std::string_view utf8);

uint32_t combiningClass(uint32_t cp);

}  // namespace et

namespace et {
// 简易大小写折叠 (ASCII; CJK 恒等) — 搜索用
std::string caseFoldUtf8(std::string_view s);
}
