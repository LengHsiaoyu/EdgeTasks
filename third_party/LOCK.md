# 第三方依赖锁定

## SQLite amalgamation

- 版本: **3.50.4** (2025-07-31)
- 原始下载: https://www.sqlite.org/2025/sqlite-amalgamation-3500400.zip
- 文件: `third_party/sqlite/sqlite3.c`, `third_party/sqlite/sqlite3.h`
  (仅取这两件, 规格 §2.1; shell.c/sqlite3ext.h 未纳入)
- SHA-256:
  - sqlite3.c `e3f5d6901e7492af4a1fc8c4d745cae84c264942524c3fbfc02b82a5ca8818c8`
  - sqlite3.h `abd1514e0351f79393d1be882830afdb40a8099e8257f311f0bfdf8486f11bea`
- 许可: Public Domain (SQLite 官方声明)
- 编译方式: 静态库, C11, `SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION SQLITE_DEFAULT_MEMSTATUS=0`

## Unicode 规范化数据 (非外部二进制依赖)

- 规格 §2.1 允许 M3 前只带 SQLite。utf8proc 原计划作为 NFC 实现，但本环境
  GitHub/jsDelivr 均不可达，改为**从本地 CPython unicodedata 生成数据表**:
  - 生成器: `tools/gen_unicode_tables.py` (可复现)
  - 数据源: CPython 3.14.9 unicodedata, **Unicode 16.0.0**
  - 产物: `src/domain/et_unicode_data.hpp` (分解 2081 / 组合类 934 / 合成对 961 / 空白 25)
  - 交叉验证: `tests/nfc_vectors.hpp` 1235 条向量, CTest domain 全过
- 许可: Unicode Character Database Terms of Use; CPython 标准库 MIT-PSF

## M3 预留 (尚未引入)

- nlohmann/json 单头文件 — 规格 §2.1 明确 M3 再取
- 引入时必须在本文件登记版本、下载链接、SHA-256、许可
