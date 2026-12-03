# 简键使用的 OpenCC 词典

这里的五份 UTF-8 文本来自 Yichen Huang 的 Python 移植包 `opencc-python-reimplemented` 0.1.7。该项目将词典归于 BYVoid 和 OpenCC 项目。文件按发布包原样保存在 `dictionary/`。[PyPI 版本记录](https://pypi.org/project/opencc-python-reimplemented/0.1.7/) · [Python 移植项目](https://github.com/yichen0831/opencc-python) · [OpenCC](https://github.com/BYVoid/OpenCC)

词典按 Apache License 2.0 授权。源代码仓库和应用发行包都应保留随词典发布的许可与署名。[许可原文](../../licenses/Apache-2.0.txt) · [上游 NOTICE](../../licenses/OpenCC-NOTICE.txt)

简键生成的 `HanJian.dat` 是这些表的衍生文件。生成器选取每行的首选译词，把条目转换为小端 UTF-16，以词典优先级和键长度分组，并生成索引。基础转换使用 `TSPhrases` 和 `TSCharacters`。启用地区词汇时，先使用 `TWPhrasesRev`、`TWVariantsRevPhrases`、`TWVariantsRev`，再进行基础转换。

## 离线重建

在仓库根目录使用 Python 3.8 或更高版本运行以下命令。生成器校验每份输入和结果的 SHA-256，只使用 Python 标准库。

~~~sh
python tools/build_dictionary.py
python tools/build_dictionary.py --check
~~~

两条命令默认使用 `data/HanJian.dat`。如需写入或检查其他位置，可指定 `--output PATH`。当前生成结果为 71,108 字节，SHA-256 为 `4f9c6c761b69b2924b88f6944c6e6775970b50197b43d7a9ccd6dfc30efe7da6`。

## 独立核对来源

如需验证来源，可下载 0.1.7 的 wheel，在本地执行以下命令。它会先校验整包 SHA-256，再逐字节比对五份文本、许可文件与 NOTICE。[PyPI 原始 wheel](https://files.pythonhosted.org/packages/30/6b/055b7806f320cc8f2cdf23c5f70221c0dc1683fca9ffaf76dfc2ad4b91b6/opencc_python_reimplemented-0.1.7-py2.py3-none-any.whl)

~~~sh
python tools/build_dictionary.py --check --verify-wheel opencc_python_reimplemented-0.1.7-py2.py3-none-any.whl
~~~

PyPI 公布的 wheel SHA-256 为 `41b3b92943c7bed291f448e9c7fad4b577c8c2eae30fcfe5a74edf8818493aa6`。
