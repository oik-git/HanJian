# Code signing policy

简键（HanJian）的 Windows 64 位（x64）和 32 位（x86）便携版属于同一项目。**v1.1.1 的两个 `HanJian.exe` 均未签名。** 各版本的签名状态以对应发行页为准。

## 发布和审核

项目维护账号为 `@oik-git`。该账号负责维护源码和构建脚本、审查外部贡献，并在启用签名后逐次人工审批发行签名请求。[项目维护账号](https://github.com/oik-git)

如获 SignPath Foundation 批准，签名范围仅包括本仓库在 GitHub 托管环境中从发行源码构建的 `HanJian.exe`。两个架构使用同一产品名 `HanJian`，产品版本和文件版本均取自同一提交的 [VERSION](VERSION)。启用签名前，参与签名的成员须在 GitHub 和 SignPath 上启用多因素身份验证。

每次发布签名版前，审批人须核对源码提交、构建记录、测试结果和两个架构的产品名称与版本。签名返回后，须校验两个 ZIP 内各自的 EXE、签名发布者、时间戳及签名有效性，再发布对应包和校验值。词典、设置和说明文件随包分发。

If SignPath Foundation approves the project and the maintainer verifies its signatures in both release packages, the release notes for that version will say “Free code signing provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).” [基金会项目条款](https://signpath.org/terms.html)

## Privacy policy · 隐私说明

Windows 便携版在本机用随包词典转换文本。简键不会把选区、手动输入的文字或剪贴板内容发送给开发者或其他服务，也不保存转换历史。程序旁的 `settings.json` 只保存快捷键、地区词汇和只复制结果等偏好。

使用快捷键时，简键借用系统剪贴板复制选区并粘贴简体结果。为恢复剪贴板，可还原的原有内容会临时保存在进程内存中。若目标尚未确认粘贴或剪贴板被占用，备份可能继续保留；确认文字已粘贴后，可从托盘菜单恢复原剪贴板。只复制结果模式会让简体文字留在剪贴板。可识别的纯图片 PixPin 截图会被转换结果覆盖。Windows 剪贴板历史记录、跨设备同步或自行安装的剪贴板工具，可能按各自设置保存或同步内容。
