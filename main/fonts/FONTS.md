# 字体来源与许可

`main/fonts/font_*.c` 是 lv_font_conv 从下面的源字体切出的位图子集，生成命令在 `tools/gen_fonts.sh`（中文部分另见 `tools/gen_cn.sh`）。每个文件头的 `Opts:` 注释记着当时用的源字体路径。

源字体有三处来源：

- `managed_components/lvgl__lvgl/...`：LVGL 9.5 仓库自带的字体。`idf.py reconfigure` 拉组件后就有，仓库里不另放。
- `tools/fonts/`：从字体官方仓库下载的原文件，和用 fontTools 切字重、加粗、倾斜得到的派生字体（脚本 `tools/fonts/make_*.py`）。
- 两个大字体（`NotoSansSC-Bold.otf`、`NotoSansCJKsc-Medium.otf`）不随仓库提供，下载地址见 `tools/gen_fonts.sh` 开头。

许可文件都在 `tools/fonts/`，Roboto Condensed 的另有一份在本目录 `OFL-RobotoCondensed.txt`。

## 生成文件 → 源字体 → 许可

| 生成文件前缀 | 源字体 | 来源 | 许可文件 |
|---|---|---|---|
| `font_num_*`、`font_mm_*` | Montserrat-Medium.ttf | LVGL `scripts/built_in_font` | `OFL-montserrat.txt` |
| `font_mb_*`、`font_gps_mb_*` | Montserrat-Bold.ttf | LVGL `tests/src/test_files/fonts` | `OFL-montserrat.txt` |
| `font_mbi_*` | Montserrat-BoldSlant12.ttf（派生：Montserrat Bold 右倾 12°） | `tools/fonts` | `OFL-montserrat.txt` |
| `font_mxb_*` | Montserrat-ExtraBold.ttf（派生：Montserrat[wght] 切 wght=800） | `tools/fonts` | `OFL-montserrat.txt` |
| `font_ms6_*`、`font_lbl_msb_*` | Montserrat-SemiBold.ttf（派生：Montserrat[wght] 切 wght=600） | `tools/fonts` | `OFL-montserrat.txt` |
| `font_cn_*`、`font_shs_*` | SourceHanSansSC-Normal.otf（思源黑体） | LVGL `scripts/built_in_font` | `OFL-SourceHanSans.txt` |
| `font_heimd_*` | S3GateHeiMd.ttf（派生：思源黑体 Normal 加粗） | `tools/fonts` | `OFL-SourceHanSans.txt` |
| `font_cnb_*`、`font_nsb_*` | NotoSansSC-Bold.otf | 需下载 | `OFL-NotoSansSC.txt` |
| `font_cnm_*`、`font_whiteface_*` | NotoSansCJKsc-Medium.otf | 需下载 | `OFL-NotoSansCJK.txt` |
| `font_cnk_*` | NotoSansSC-Black-sub.ttf（派生：Noto Sans SC 切 wght=900 的子集） | `tools/fonts` | `OFL-NotoSansSC-Black.txt` |
| `font_dj_*` | DejaVuSans.ttf | LVGL `scripts/built_in_font` | `LICENSE-DejaVu.txt` |
| `font_djb_*` | S3GateDjBd.ttf（派生：DejaVu Sans 加粗） | `tools/fonts` | `LICENSE-DejaVu.txt` |
| `font_px_*` | unscii-8.ttf | LVGL `scripts/built_in_font` | 公有领域（作者 Viznut），无许可文件 |
| `font_lato_*` | Lato-Regular.ttf | LVGL `examples/libs/freetype` | `OFL-lato.txt` |
| `font_latob_*` | Lato-Bold.ttf | `tools/fonts` | `OFL-lato.txt` |
| `font_smd_*`、`font_ssm_*` | S3GateSansMd.ttf、S3GateSansMdPRND.ttf（派生：Liberation Sans Regular 加粗） | `tools/fonts`，原字体在 LVGL `src/libs/freetype` | `OFL-liberation.txt` |
| `font_sbd_*` | S3GateSansBd.ttf（派生：Liberation Sans Regular 加粗） | `tools/fonts` | `OFL-liberation.txt` |
| `font_sw*_*` | S3GateWide-450/500/800/900.ttf（派生：Orbitron[wght] 切固定字重） | `tools/fonts` | `OFL-orbitron.txt` |
| `font_rc_*` | Roboto Condensed Bold（从 OpenRide 固件拷来的现成位图） | OpenRide | `main/fonts/OFL-RobotoCondensed.txt` |
| `font_rcb_*` | RobotoCondensed-Bold.ttf | `tools/fonts` | `OFL-RobotoCondensed.txt` |
| `font_rcbk_*` | RobotoCondensed-Black.ttf、RobotoCondensed-BlackSlant6.ttf（派生：右倾 6°） | `tools/fonts` | `OFL-RobotoCondensed.txt` |
| `font_rcbi_*` | RobotoCondensed-BoldSlant10.ttf（派生：右倾 10°） | `tools/fonts` | `OFL-RobotoCondensed.txt` |
| `font_rm_*` | Roboto-Medium.ttf | `tools/fonts` | `Apache-2.0-Roboto.txt` |
| `font_bc_*`、`font_bcm_*`、`font_bcs_*` | BarlowCondensed-Bold/Medium/SemiBold.ttf | `tools/fonts` | `OFL-barlowcondensed.txt` |
| `font_jo5_*`、`font_jo6_*` | Jost-Medium.ttf、Jost-SemiBold.ttf（派生：Jost[wght] 切字重） | `tools/fonts` | `OFL-jost.txt` |
| `font_jbi5_*` | JetBrainsMono-MediumItalicSZ.ttf（派生：JetBrains Mono Italic 切 wght=500，0 换成斜杠零） | `tools/fonts` | `OFL-jetbrainsmono.txt` |
| `font_ox4_*`、`font_ox5_*`、`font_ox6_*` | Oxanium-Regular/Medium/SemiBold.ttf（派生：Oxanium[wght] 切字重） | `tools/fonts` | `OFL-oxanium.txt` |
| `font_rjb_*` | Rajdhani-Bold.ttf | `tools/fonts` | `OFL-rajdhani.txt` |
| `font_p4_*`、`font_p5_*`、`font_p5n_*`、`font_p6b_*` | S3GatePixel*.ttf（本项目自己画的点阵字，`make_pixel5x7.py`、`make_pixel5x7n.py`、`make_pixel6x9b.py` 生成） | `tools/fonts` | 本项目许可 |

## 派生字体的原字体版权行

OFL 要求修改版保留原字体的版权声明，并且不能用原字体的保留名，所以派生字体都改名为 `S3Gate*`。下面这些派生字体的 name 表 copyright 字段（nameID 0）已写回原字体版权行，许可字段（nameID 13）指向对应许可文件：

| 派生字体 | 原字体 | 原字体版权行 |
|---|---|---|
| S3GateDjBd.ttf | DejaVu Sans 2.35 | Copyright (c) 2003 by Bitstream, Inc. All Rights Reserved. Copyright (c) 2006 by Tavmjong Bah. All Rights Reserved. DejaVu changes are in public domain |
| S3GateHeiMd.ttf | Source Han Sans SC Normal 2.004 | © 2014-2021 Adobe (http://www.adobe.com/), with Reserved Font Name 'Source'. |
| S3GateSansMd.ttf、S3GateSansMdPRND.ttf、S3GateSansBd.ttf | Liberation Sans Regular | Digitized data copyright (c) 2010 Google Corporation. Copyright (c) 2012 Red Hat, Inc. |
| S3GateWide-*.ttf | Orbitron | Copyright 2018 The Orbitron Project Authors (https://github.com/theleagueof/orbitron) |

`tools/fonts/make_embolden_n.py` 生成新字体时不会自动写这些字段。重新生成上面的派生字体后，要再把原字体版权行写回 name 表。
