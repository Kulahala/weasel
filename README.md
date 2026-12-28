【小狼毫】輸入法
================

基於 中州韻輸入法引擎／Rime Input Method Engine 等開源技術

式恕堂 版權所無

[![Download](https://img.shields.io/github/v/release/Kulahala/weasel)](https://github.com/Kulahala/weasel/releases/latest)
[![Build status](https://github.com/rime/weasel/actions/workflows/commit-ci.yml/badge.svg)](https://github.com/rime/weasel/actions/workflows/commit-ci.yml)
[![GitHub Tag](https://img.shields.io/github/tag/rime/weasel.svg)](https://github.com/rime/weasel)

授權條款：GPLv3

項目主頁：https://rime.im

> **衍生定制說明（Kulahala Fork）**：本倉庫基於官方 [rime/weasel](https://github.com/rime/weasel)（`78ca35b`）修改，依據 GPLv3 協議公開對應源碼與改動。當前新增特性：
> - **中文符號自動補全**：在中文非候選上屏狀態自動補全成對括號（`（）`、`【】`、`《》`、`「」`、`『』`、`()`、`[]`、`{}`）並將光標移入中間，支持空括號成對退格刪除與右括號跳過。
> - **開關持久化**：在「輸入法設定 (&S)」方案選單頁面提供 `启用中文括号自动补全` 實時勾選開關（記錄於 `HKCU\Software\Rime\Weasel\AutoPairBrackets`）。
> - **進程級規則控制**：默認跳過終端與部分遊戲進程（如 `wt.exe`、`pwsh.exe`、`cs2.exe` 等），並支持在 `weasel.custom.yaml` 的 `app_options.<進程名>.auto_pair` 中覆蓋。
> - **原生 WebDAV 雙向同步**：右鍵菜單新增 `云同步与规则设置 (&W)` 圖形化配置界面（支持 WebDAV 開關、密碼 DPAPI 本機加密、定時間隔、立即同步），自動雙向同步自定義配置規則與用戶詞庫並觸發熱部署，無需外部腳本。
> - **公共補全規則熱更新（默認關閉）**：同一設置面板支持可選開啓 GitHub 規則清單熱同步（需可訪問 GitHub），免重裝同步新增軟件排除名單與配對規則（個人 `app_options` 永遠優先）。
> - **獨立檢查更新源**：更新檢查通道指向本倉庫 `Kulahala/weasel`，避免用戶點擊“檢查新版本”時誤下載官方包覆蓋定制功能。
> - **開箱內置霧凇拼音與單字調頻優化**：安裝包整合了開源 [霧凇拼音（rime-ice）](https://github.com/iDvel/rime-ice) 詞庫與 `single_char_han_first` 單字母中文優先調頻濾鏡，兩者均依 GNU GPLv3 協議集成。
> - **v0.17.8 输入改进**：原生 x64 本地 25M 缓存模型、长句拼音纠错、Emoji 独立动态调频，并提供可手动更新的雾凇公共词库。模型离线运行；不可用时回退原排序。词库更新保留个人调频和私人词库。
> - **v0.17.14 中文拼音纠错**：AMD64 增强引擎改进漏键、换位、多按与长句双错纠错，并修复学习后部分候选消失的问题。保留合法拼音、原始字母回车输入和个人词库。
> - **安装体验**：移除无条件重启提示；实际需要时仍提示。

您可能還需要 RIME 用於其他操作系統的發行版：

  * ibus-rime、fcitx5-rime 或 fcitx-rime 用於 Linux
  * 【鼠鬚管】用於 macOS （64位）


第三方组件与许可：本分支及其修改遵循 GPLv3。雾凇拼音、动态 Emoji 公共字典来源于 [iDvel/rime-ice](https://github.com/iDvel/rime-ice)（GPLv3）；本地候选重排使用 [chinese-ime-lm](https://github.com/metasequoiaime/chinese-ime-lm) 的原始 25M cached v2 模型（Apache-2.0），其 LICENSE、NOTICE、model.json、训练语料署名与模型元数据随安装包保留。ONNX Runtime 遵循 MIT，包含其 ThirdPartyNotices。librime 使用 BSD-3-Clause；本仓库保留完整修改补丁、固定来源和构建步骤。详见 [公共词库说明](docs/public-dictionary-release.md) 及 [第三方组件与模型说明](docs/third-party-ime.md)。


安裝輸入法
----------

定制版下载：[最新正式版](https://github.com/Kulahala/weasel/releases/latest) · [Nightly 测试版](https://github.com/Kulahala/weasel/releases/tag/latest)。请在发行页的 Assets 下载 `*-installer.exe`，不是 Tags 页的源码压缩包。

维护者：对已在 `master` 的提交推送 `0.17.5` 或 `v0.17.5` 这样的版本标签；两种 Windows 构建和测试通过后，GitHub Actions 才会发布正式版。同一版本只使用一种标签命名，不移动已发布标签。

本品適用於 Windows 8.1 ~ Windows 11

初次安裝時，安裝程序將顯示「安裝選項」對話框。

若要將【小狼毫】註冊到繁體中文（臺灣）鍵盤佈局，請在「輸入語言」欄選擇「中文（臺灣）」，再點擊「安裝」按鈕。

安裝完成後，仍可由開始菜單打開「安裝選項」更改輸入語言。

使用輸入法
----------

選取輸入法指示器菜單裏的【中】字樣圖標，開始用小狼毫寫字。

可通過快捷鍵 <kbd>Ctrl+`</kbd> 或 <kbd>F4</kbd> 呼出方案選單、切換輸入方式。

定製輸入法
----------

通過 開始菜單 » 小狼毫輸入法 訪問設定工具及常用位置。

用戶詞庫、配置文件位於 `%AppData%\Rime`，可通過菜單中的「用戶文件夾」打開。高水平玩家調教 Rime 輸入法常會用到。

修改詞庫、配置文件後，須「重新部署」方可生效。

定製 Rime 的方法，請參考 Wiki [《定製指南》](https://github.com/rime/home/wiki/CustomizationGuide)。如需定製 Weasel 獨有的樣式和行為，請參考本倉庫 [Wiki 頁面](https://github.com/rime/weasel/wiki)。

致謝
----

### 輸入方案設計：

  * 【朙月拼音】系列及【八股文】詞典
    - 部分數據來源於 CC-CEDICT、Android 拼音、新酷音、opencc 等開源項目
    - 維護者：佛振、瑾昀
  * 【注音／地球拼音】
    - 維護者：佛振、瑾昀
  * 【倉頡五代】
    - 發明人：朱邦復先生
    - 碼表源自 www.chinesecj.com
    - 構詞碼表作者：惜緣

  【五笔】【粵拼】【上海／蘇州吳語】【中古漢語拼音】【國際音標】等衆多方案
  不再以安裝包預裝形式提供。可由 <https://github.com/rime/plum> 下載安裝。

### 程序設計：

  * [佛振](https://github.com/lotem)
  * [鄒旭](https://github.com/zouxu09)
  * [Xiangyan Sun](https://github.com/wishstudio)
  * [Prcuvu](https://github.com/Prcuvu)
  * [nameoverflow](https://github.com/nameoverflow)
  * [fxliang](https://github.com/fxliang)
  * [Azuk 443](https://github.com/determ1ne)

  查看更多 [代碼貢獻者](https://github.com/rime/weasel/graphs/contributors)

### 美術：

  * 圖標設計／[Patricivs](https://github.com/Patricivs)
  * 配色方案／Aben、P1461、Patricivs、skoj、佛振、五磅兔

### 本品引用了以下開源軟件：

  * [Boost C++ Libraries](http://www.boost.org/) (Boost Software License)
  * [curl](https://curl.haxx.se/) (MIT/X derivate license)
  * [google-glog](https://github.com/google/glog) (BSD 3-Clause License)
  * [Google Test](https://github.com/google/googletest) (BSD 3-Clause License)
  * [LevelDB](https://github.com/google/leveldb) (BSD 3-Clause License)
  * [librime](https://github.com/rime/librime) (BSD 3-Clause License)
  * [marisa-trie](https://github.com/s-yata/marisa-trie) (BSD 2-Clause License, LGPL 2.1)
  * [OpenCC / 開放中文轉換](https://github.com/BYVoid/OpenCC) (Apache License 2.0)
  * [plum](https://github.com/rime/plum) (GNU Lesser General Public License v3.0)
  * [WinSparkle](https://github.com/vslavik/winsparkle) (MIT License)
  * [yaml-cpp](https://github.com/jbeder/yaml-cpp) (MIT License)
  * [7-Zip](https://www.7-zip.org) (GNU LGPLv2.1+ with unRAR restriction)

問題與反饋
----------

發現程序有 bug，請到 GitHub 反饋
<https://github.com/rime/weasel/issues>

歡迎提交 pull request
<https://github.com/rime/weasel/pulls>

Rime 輸入法（不限於 Windows 平臺）功能、使用方法與配置相關的問題，請反饋到
<https://github.com/rime/home/issues>

聯繫方式
--------

技術交流，歡迎光臨 [Rime 代碼之家](https://github.com/rime/home)，或致信 Rime 開發者 <rimeime@gmail.com>

謝謝！
