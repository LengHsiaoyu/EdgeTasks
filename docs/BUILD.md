# EdgeTasks 构建说明 (M0/M1)

## 实际使用的工具链 (本机验证版本)

| 组件 | 版本 | 说明 |
|---|---|---|
| 交叉编译器 | Zig 0.17.1 (clang + lld + mingw-w64 头/库) | 目标 `x86_64-windows-gnu` |
| CMake | 4.5.2 | pip 安装于隔离 venv |
| Ninja | 1.13.2 | pip 安装于隔离 venv |
| Python | 3.14.9 | 表生成 / PE 补丁 / venv 宿主 |
| SQLite | 3.50.4 amalgamation | 静态编译进 EXE |
| 运行平台 | WSL2 Ubuntu + Windows 11 (10.0.26100) x64 | GUI 经 interop 在真实桌面验证 |

**与规格差异**: 规格 §2.1 首选 MSVC x64。本机 Windows 无 Visual Studio 且
不允许自动安装系统级软件，故首轮用 Zig 交叉工具链产出同样满足
"Win32 Unicode + C++20 + 静态 SQLite + 单 EXE 无第三方 DLL" 的产物。
CMakeLists 同时保留完整 MSVC 路径 (`/MT`、`/utf-8 /W4 /permissive- /EHsc`、
`enable_language(RC)`)，装好 VS 2022 "使用 C++ 的桌面开发" 负载后可直接用
下方"MSVC 构建"命令复现，源码无需改动。

## 隔离环境

所有构建工具都在 venv 内，未改动系统：

```bash
python3 -m venv /home/lxy/code/TaskTool/.venv-edge
/home/lxy/code/TaskTool/.venv-edge/bin/pip install -i https://mirrors.aliyun.com/pypi/simple/ ziglang cmake ninja
Z=/home/lxy/code/TaskTool/.venv-edge/lib/python3.14/site-packages/ziglang/zig
chmod +x $Z && ln -sf $Z /home/lxy/code/TaskTool/.venv-edge/bin/zig
```

## Zig 交叉构建 (本机已验证)

从工程根目录执行:

```bash
export PATH=/home/lxy/code/TaskTool/.venv-edge/bin:$PATH
export ZIG=/home/lxy/code/TaskTool/.venv-edge/lib/python3.14/site-packages/ziglang/zig

cmake -S . -B out/win -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-zig-x64-windows.cmake -DBUILD_TESTING=ON
cmake --build out/win --parallel
ctest --test-dir out/win --output-on-failure --no-tests=error

cmake -S . -B out/win-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug \
      -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-zig-x64-windows.cmake -DBUILD_TESTING=ON
cmake --build out/win-debug --parallel
ctest --test-dir out/win-debug --output-on-failure --no-tests=error
```

产物: `out/win/EdgeTasks.exe` (PE32+ GUI x64, 仅依赖系统 DLL, 见 HANDOFF)。默认全量构建同时生成相同内容的 `out/win/EdgeTasks-0.1.7.exe`。版本从 CMake 项目版本生成；发布时可通过 `EDGETASKS_RELEASE_REPO` 指定 [更新仓库](UPDATE_CHANNEL.md)。
注: zig cc 驱动不透传 `-subsystem`，GUI 子系统由 `tools/pe_set_gui.py`
在链接后改写 PE 可选头 (console 3 → GUI 2)。

Windows CTest 另含 `win_ui`（隐藏控件和隔离桌面的界面回归）、`win_accent`（调色板与对比度）与 `win_icon`（使用 Windows 图标提取器读取两份 EXE 并验证资源）。这些测试均不启动正式面板，不触碰用户数据库。测试开关为 `EDGETASKS_BUILD_TESTS`（默认 `ON`）。

## MSVC 构建 (Windows 开发者 PowerShell, 待有 VS 环境后验证)

```powershell
cmake -S . -B out/msvc-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build out/msvc-release --parallel
ctest --test-dir out/msvc-release --output-on-failure --no-tests=error
dumpbin /DEPENDENTS out/msvc-release/EdgeTasks.exe
```

## Linux 原生构建 (域/存储层回归, 不含 GUI)

```bash
cmake -S . -B out/linux -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build out/linux --parallel
ctest --test-dir out/linux --output-on-failure --no-tests=error
```

## 运行与隔离数据目录

```powershell
$demo = Join-Path ([IO.Path]::GetTempPath()) ('EdgeTasks-demo-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $demo | Out-Null
& .\out\win\EdgeTasks.exe --data-dir "$demo"
```

- 显式 `--data-dir` 无效时直接报错退出，不回落 `%LOCALAPPDATA%`。
- 不带参数启动时使用 `%LOCALAPPDATA%\EdgeTasks` (自动创建)。
- 自动化/演示一律用隔离目录；测试禁止触碰正式目录。

## 生成物 (非手工编辑)

- `src/domain/et_unicode_data.hpp`、`tests/nfc_vectors.hpp` ← `tools/gen_unicode_tables.py`
- `resources/app.ico` ← `tools/gen_icon.py`
