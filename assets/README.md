# 简键图标

绿色底上的白色「简」字由独立绘制的圆角笔画组成。形状、颜色和位置都保存在 [hanjian.svg](hanjian.svg)，图标随项目主许可发布。

Windows 使用 `hanjian.ico`，macOS 使用 `hanjian.icns`。两份文件已经生成，日常编译直接使用。修改图稿后，使用 Python 和 Pillow 9.1 或更高版本在仓库根目录运行以下命令。

~~~sh
python tools/build_icons.py
~~~
