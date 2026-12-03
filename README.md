# 简键 HanJian

选中繁体中文，按 **Ctrl+Q**，简键会把选区替换为简体。支持 Windows 32 位、64 位，以及搭载 Intel 或 Apple 芯片的 macOS 11 及以上版本。转换在本机完成，调用时才读取词典。

## 下载

Windows 用户可下载 1.1.1 便携版，解压后即可使用。

- [Windows 64 位便携版](https://github.com/oik-git/HanJian/releases/download/v1.1.1/HanJian-1.1.1-Windows-x64.zip)
- [Windows 32 位便携版](https://github.com/oik-git/HanJian/releases/download/v1.1.1/HanJian-1.1.1-Windows-x86.zip)

这个版本的两个 `HanJian.exe` 均未签名。签名状态、审核流程与剪贴板隐私见 [Code signing policy](CODE_SIGNING_POLICY.md)。

macOS 版暂时仅提供源码，可按 [macOS 构建说明](#macos) 自行构建。

[查看最新版本和发行说明](https://github.com/oik-git/HanJian/releases/latest)

## 使用和换键

| 系统 | 启动 | 修改全局快捷键 |
| --- | --- | --- |
| Windows | 解压便携包，双击 `HanJian.exe`。保留旁边的 `HanJian.dat`。 | 双击托盘的「简」→「录制新快捷键」→ 按下新组合 →「应用快捷键」。 |
| macOS | 将自行构建的「简键.app」放入「应用程序」。首次使用全局转换时，在系统的「辅助功能」设置中允许简键。 | 菜单栏「简」→「设置与手动转换」→「录入新快捷键…」→ 按下新组合 →「应用快捷键」。 |

例如要改为 **Ctrl+Shift+8**，在录制时按住 Ctrl 和 Shift，再按键盘顶排的 8。新组合会先显示在窗口里。按 Esc 可以取消录制，应用成功后会记住设置，下次启动继续使用。如果新组合已被占用，原有快捷键继续生效。

字母 A–Z 和顶排数字 0–9 可以配合修饰键使用；功能键也可单独设置。Windows 支持 F1–F11，并保留 Ctrl+C、Ctrl+V。Mac 支持 F1–F12，并保留 Command+C、V、X、Q；部分功能键已分配给 macOS。Mac 默认快捷键中的 Ctrl 指 **Control（⌃）**。

勾选「地区词汇」可以把「滑鼠」转成「鼠标」。网页正文等只读位置可以使用「只复制结果」。自动替换写入纯文本，富文本编辑器里的复杂格式可能改变。更多用法见 [Windows 使用说明](docs/windows.txt) 和 [macOS 使用说明](docs/macos.txt)。

## 从源码构建

仓库随附编译好的词典和生成它的五份上游文本。构建应用无需下载额外词典。使用 Python 3.10 或更新版本可从仓库根目录核对词典：

```sh
python3 tools/build_dictionary.py --check
```

### Windows

在 64 位 Windows 上，用 Python 和 Zig **0.13.0** 可以构建并测试两个架构。如果已在 PATH 中安装这个版本的 `zig`，跳过第一行。

```powershell
python -m pip install ziglang==0.13.0
python tools/build_windows.py --arch x64 --test
python tools/build_windows.py --arch x86 --test
```

构建会运行可执行文件自检；`--test` 另行运行快捷键录制、配置保存、注册失败回滚和剪贴板回归。输出 ZIP 位于 `dist/`。Windows 版将用户配置写在程序旁的 `settings.json`；更新已解压的程序时请保留自己的设置。

### macOS

在安装了 Xcode Command Line Tools 的 Mac 上，从仓库根目录运行：

```sh
bash tools/build_macos.sh --test
```

脚本使用 Apple Clang 构建 arm64 与 x86_64，以 `lipo` 合并、添加本地签名并验证，再运行转换自检。附加测试使用 Python 3。通用应用的 ZIP 位于 `dist/`。本地签名不包含 Developer ID 或 Apple 公证。

## 项目结构

- `src/windows/` 和 `src/macos/` 分别包含 Win32 和 Cocoa 应用源码。
- `tests/` 包含设置、剪贴板和词典回归测试。
- `data/` 包含打包词典和 Windows 的默认设置。`third_party/opencc/` 记录词典来源、版本和校验方式。
- `tools/` 包含构建脚本、词典生成器和图标生成器。`assets/` 中的 SVG 是图标源文件。
- GitHub Actions 在推送、拉取请求或手动触发时构建并测试 Windows 和 macOS 版本。工作流的 Artifacts 提供 Windows 32 位和 64 位 ZIP。

## 许可证

简键的程序、构建工具与原创图标使用 Apache License 2.0。OpenCC 词典保留上游的授权和署名。详见 [LICENSE](LICENSE)、[NOTICE](NOTICE) 和 [词典来源](third_party/opencc/README.md)。
