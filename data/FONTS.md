# 界面字库的来源和构建

以下四份 ui_*.efnt 是生成界面子集的原始字库。构建前，`tools/pio_ui_fonts.py` 调用 `tools/ui_fonts.py`，从 src 下的源码字符串和可打印 ASCII 提取字形。主字库优先，缺字由同字号的 Noto 补齐。两套来源都缺少固定字符时，构建会报告对应码位。全角空格在显示前换成两个半角空格。

生成的头文件位于 `.pio/ui_fonts/<环境名>/ui_fonts_generated.h`。发布固件只包含 20、26 像素两份子集和四份桌面数字字库。未对时提示复用 26 像素标题和 20 像素说明文字。正常编译只需要仓库中的 EFNT，重做原始字库才需要下方 TTF。测试脚本为 `tools/test_ui_fonts.py`。

| 文件 | 字体 | 字号 | 收的字 | 用途 |
|---|---|---|---|---|
| `ui_big.efnt` | 霞鹜新晰黑 LXGW Neo XiHei v1.309 | 26 | GB2312（约 8100 字） | 菜单、标题、提示框 |
| `ui_small.efnt` | 同上 | 20 | 同上 | 页眉页脚、说明文字 |
| `ui_han_20.efnt` / `ui_han_26.efnt` | Noto Sans SC | 20 / 26 | 对应主字库缺少的统一汉字和常用标点等 | 界面补字，开机即可用 |
| `desk_clock.efnt` | Barlow Condensed SemiBold | 224 | `0123456789:-` | 桌面大时钟 |
| `desk_num54.efnt` | Barlow Condensed Medium | 54 | `0123456789.:%-+` | 桌面读数、跳转进度、设置时间 |
| `desk_num34.efnt` | 同上 | 34 | 同上 | 桌面读书进度 |
| `desk_num24.efnt` | 同上 | 24 | 同上 | 桌面电量 |

动态文字先查界面子集。阅读时优先用已加载的正文字库补字，桌面优先按字读取 SPIFFS 中的文楷 28（兼容旧版 24），两者都缺字时尝试内置文泉驿。界面补字不改变正文排版。

## 重新生成

`tools/makefont.py`（要 pillow、fonttools）。Barlow 的 TTF 放在 `tools/fonts/`；霞鹜新晰黑太大（7MB）没放进来，
从 https://github.com/lxgw/LxgwNeoXiHei/releases 下载 `LXGWNeoXiHei.ttf`。

```
python tools/makefont.py LXGWNeoXiHei.ttf --sizes 20 26 --name ui --gb2312 --out 输出目录
python tools/makefont.py tools/fonts/BarlowCondensed-SemiBold.ttf --sizes 224 --name clock --mode ss --chars "0123456789:-" --out 输出目录
python tools/makefont.py tools/fonts/BarlowCondensed-Medium.ttf --sizes 54 34 24 --name num --mode ss --chars "0123456789.:%-+" --out 输出目录
```

生成的文件按上表改名放到这里。

补字用 Noto Sans SC 2.04。Windows 11 的字体可直接用 `C:/Windows/Fonts/NotoSansSC-VF.ttf`，也可从 [Noto CJK](https://github.com/notofonts/noto-cjk) 获取。重新生成补字之前，先把主字库放在 `data/` 下。

```
python tools/makefont.py C:/Windows/Fonts/NotoSansSC-VF.ttf --sizes 20 --name ui_han --missing-from data/ui_small.efnt --mode aa --out data
python tools/makefont.py C:/Windows/Fonts/NotoSansSC-VF.ttf --sizes 26 --name ui_han --missing-from data/ui_big.efnt --mode aa --out data
```

## 许可

- LXGW Neo XiHei 由 LXGW 制作，以 SIL Open Font License 1.1 发布（https://github.com/lxgw/LxgwNeoXiHei）。
- Barlow 由 The Barlow Project Authors 制作，以 SIL Open Font License 1.1 发布（https://github.com/jpt/barlow，许可全文见 `tools/fonts/Barlow-OFL.txt`）。
- 固件补字基于 Noto Sans SC，以 SIL Open Font License 1.1 发布，许可全文见 `tools/fonts/NotoSansSC-OFL.txt`。

OFL 允许把字体嵌入软件、和软件一起分发；转换后的点阵文件同样遵守 OFL，不能单独出售。
