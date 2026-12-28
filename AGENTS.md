# Weasel 项目协作指南

本仓库是 `Kulahala/weasel`，基于 Rime 的 Windows 输入法小狼毫定制版。功能约定见 `README.md` 和 `presets/README.*.md`。复现本分支构建和测试时以 `.github/workflows/ci.yml` 为准，`INSTALL.md` 介绍的是上游通用流程。

## 从哪里改

- **按键与上屏**　从 `WeaselTSF/KeyEventSink.cpp` 追到 `WeaselIPC/` 客户端、`WeaselIPCServer/` 服务端和 `RimeWithWeasel/RimeWithWeasel.cpp` 的 `ProcessKeyEvent`。返回结果由 `WeaselIPC/ResponseParser.cpp` 解析，`WeaselTSF/EditSession.cpp` 处理上屏。改按键时检查 `OnTestKeyDown` 和 `OnKeyDown` 是否重复发送同一按键。
- **跨进程配置**　改 `config.*` 字段时一起核对 `include/WeaselIPCData.h`、服务端响应、`WeaselIPC/Configurator.cpp` 和 TSF 消费端。联调时使用同一版本的客户端和服务端。
- **界面与部署**　`WeaselUI/` 负责候选窗布局和绘制，`WeaselServer/` 负责服务生命周期、托盘和更新检查，`WeaselDeployer/` 负责方案部署、设置、WebDAV 和公共词库，`WeaselSetup/` 负责输入法注册和语言配置。
- **默认配置与数据**　`output/data/weasel.yaml`、`output/install.nsi` 和部分运行文件受 Git 跟踪。清理前用 `git ls-files output` 确认范围。雾凇方案和 Lua 的打包逻辑在 `presets/bundle_rime_ice.py`，增强版在此基础上运行 `presets/stage_ime_ort_amd64.py`。改生成内容时从源文件或生成脚本入手。

## 构建与编辑

- 从仓库根目录使用 Visual Studio 开发者 PowerShell，准备 C++ 桌面工具、ATL/MFC 和 Windows SDK。用 `git submodule status` 检查 `librime` 和 `plum`。首次配置可从 `env.vs2022.bat` 创建本地 `env.bat`，核对 `BOOST_ROOT` 的实际路径。CI 的 Weasel 前端使用 Boost 1.84，librime 构建脚本单独准备 Boost 1.92。`weasel.props` 由 `weasel.props.template` 生成。
- 已备好 Boost、对应架构的 Rime 和 WinSparkle 依赖时，运行 `.\build.bat weasel` 或 `.\xbuild.bat weasel` 构建 x64 和 Win32。两个脚本在 `output\WeaselServer.exe` 存在时会调用它的 `/q` 退出服务。只需验证独立逻辑时优先跑下方测试。
- 发布用的 librime 由 `.github/scripts/build_repeat_librime.ps1` 按固定提交应用 `patches/` 并同插件一起编译。`.\build.bat all` 走子模块，无法复现这套补丁。区分 x86、x64 基础版和仅原生 AMD64 使用的 `-Enhanced` 版，保留模型不可用时的回退路径。
- 打包前按 CI 准备带 `bundled_winsparkle.patch` 的 WinSparkle、引擎、雾凇数据和模型，再用 NSIS 执行打包流程。两条构建入口是 `.\build.bat arm64 installer` 和 `.\xbuild.bat arm64 installer`，产物在 `output/archives/`。
- C++ 使用 C++17，遵循 `.clang-format` 的 Chromium 风格并保留 include 顺序。仓库脚本 `.\clang-format.ps1 -i` 只检查，`-n` 会批量改写。CI 使用 clang-format 18。新增源文件或依赖时同时核对 `.vcxproj` 和 `xmake.lua`。
- 保留现有 `.rc` 文件的 UTF-16 LE BOM，按 `.gitattributes` 保持补丁、模型许可和字典文件的字节格式。更新依赖时核对来源、哈希和随包声明，见 `docs/third-party-ime.md`。

## 按改动验证

在开发者 PowerShell 中运行单个独立测试。可将 `$name` 换成 `TestWeaselGameInput`、`TestWebDavSnapshotSync` 或 `TestEmojiArrowPolicy`。

```powershell
$name = 'TestWeaselQuotePair'
$out = Join-Path $env:TEMP "weasel-$(New-Guid)"
cl.exe /nologo /std:c++17 /utf-8 /EHsc /W4 /WX "/Fo$out.obj" "/Fe$out.exe" ".\test\$name.cpp"
if ($LASTEXITCODE) { throw "编译失败 $name" }
& "$out.exe"
if ($LASTEXITCODE) { throw "测试失败 $name" }
```

- **输入行为**　游戏会话检查英文直通、切换中文和失焦复位。游戏模式禁用自动配对，其余应用的 `app_options` 可覆盖公共配对规则。引号测试兼顾 `xi'an`、英文模式、退格和跳过右引号。涉及 TSF 或候选窗时，另记真实应用中的验证结果。
- **引擎与学习**　按 CI 编译对应的 C++ 探针，再用 `test/TestWeaselEnhancedEngine.py` 和 `test/TestWeaselEmojiLearning.py` 在临时用户目录验证打包后的 DLL 和数据。纠错用例检查整串输入能否一次上屏（`FULL`），同时检查 Enter 原样上屏（`RAW`）。连打调频由核心构建脚本运行 `test/TestRimeRepeatLearning.py`。
- **词库与同步**　公共词库事务测试见 `.github/workflows/public-dictionary.yml`，更新范围和个人覆盖保护见 `docs/public-dictionary-release.md`。使用测试数据，避免读写现用 `%APPDATA%\Rime`、真实 WebDAV 账户或私人词库。
- **安装和发布**　版本与更新源测试用 `python -B .\test\TestWeaselReleaseVersion.py`。`test/TestWeaselUpgrade.ps1` 会安装软件并修改系统语言设置，仅在一次性 GitHub Actions 运行器执行。正式版标签指向 `master` 已包含的提交，同一版本只用 `X.Y.Z` 或 `vX.Y.Z` 其中一种。`update/appcast.xml` 由发布流程校验安装包后更新。
