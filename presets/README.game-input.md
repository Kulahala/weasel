# 游戏输入模式

只按明确的游戏进程生效。正式版内置以下游戏本体，启动器、其他游戏和日常软件不受影响：

| 游戏 | 进程名 |
| --- | --- |
| 英雄联盟 | `League of Legends.exe` |
| Counter-Strike 2 | `cs2.exe` |
| 无畏契约 / VALORANT | `VALORANT-Win64-Shipping.exe` |
| 三角洲行动 / Delta Force | `DeltaForceClient-Win64-Shipping.exe` |

要关闭某个内置条目，在小狼毫用户目录的 `weasel.custom.yaml` 中加入以下配置，已有 `patch:` 时合并到同一段：

```yaml
patch:
  "app_options/cs2.exe/game_mode": false
```

重新部署，必要时重新打开该游戏以建立新输入会话。要给其他游戏开启，将 `cs2.exe` 换为任务管理器“详细信息”里实际承载文本输入的进程名（小写），并设为 `true`。不要填启动器名；不同发行版进程名如果不一样，也可这样添加。

- 进入配置的游戏会话时默认英文直通。移动、冲刺、空格、Esc 等普通按键不会送进 Rime 处理；游戏也不会触发括号补全。
- 在支持 Windows 文本服务的游戏聊天框内，按 **Ctrl+Shift+F12** 切换中文，再按一次回英文。游戏占用了这个组合时，可用小狼毫语言栏切换。单按 Shift、Ctrl 或 Caps Lock 不切换游戏的中英模式。
- 失去输入焦点后该游戏回到英文，未上屏的聊天输入丢弃；切到编辑器不会用游戏语言覆盖编辑器。小狼毫不猜测聊天框开关，不安装全局按键钩子。绕过 Windows 文本服务的游戏界面不会收到这个输入法快捷键。

建议实测：全屏/无边框分别检查 WASD、Shift 冲刺、空格和 Esc；打开聊天、切中文上屏、切回英文；Alt+Tab 往返，确认两边语言状态独立。
