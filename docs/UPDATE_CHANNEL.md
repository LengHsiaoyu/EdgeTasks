# 不自建服务器的版本发布和更新

用 GitHub Releases 托管新版 EXE。不需要自建服务器，也不需要给客户端配置 GitHub 令牌。源码若不公开，可单建一个公开的仓库，仅放说明和发行文件；不要上传任务数据库、个人日志或本机路径配置。

## 发布方

1. 更新 `CMakeLists.txt` 中 `project(EdgeTasks VERSION …)`，构建 Windows x64 Release。EXE 文件名、Windows 文件属性和「关于」窗口共用该版本。
2. 在 GitHub 仓库的 Releases 页面发布正式版，用 `vX.Y.Z`（例如 `v0.1.3`）作为标签。上传 `out/win/EdgeTasks-X.Y.Z.exe` 作为 Release 附件；不要只发布 Git 标签、草稿或预发行版。可另附本版说明和校验文件。
3. 发布方可在 CMake 配置时加 `-DEDGETASKS_RELEASE_REPO=你的账号/发布仓库`，这样单发 EXE 即可检查。也可以不重编译，在 EXE 同目录放一个 UTF-8 的 `EdgeTasks.update.txt`，只写一行 `你的账号/发布仓库` 或对应的 `https://github.com/账号/仓库` 地址。该文件优先于编译内置值；只使用可信来源提供的配置。
4. 未配置时，「关于」仍显示版本，检查更新和打开发布页不可用。当前本地构建没有绑定任何仓库，也未替你发布或上传文件。

## 使用者

「⋯ → 关于与检查更新」→「检查更新」。发现新版后打开发布页，下载作者上传的 EXE。先彻底退出旧版（若已隐藏到托盘，仍需退出），再运行新版。普通使用沿用 `%LOCALAPPDATA%\EdgeTasks`，无须移动数据；如果之前用 `--data-dir`，请在新版继续传相同参数。升级前建议在程序关闭时备份数据目录。

检查仅在点击时联网，用 Windows HTTP 查询已配置的 GitHub 仓库的 `/releases/latest`，只比对正式数字版本。不会读取或发送任务数据、自动下载、替换 EXE 或后台检查。网络不通时，可由发布方另行分发同一个 EXE，手动升级。

参考：[GitHub 官方文档：链接到最新发行版](https://docs.github.com/en/repositories/releasing-projects-on-github/linking-to-releases)。
