# 第三方组件与许可声明（THIRD_PARTY_NOTICES）

MoInk 本体以 **GNU General Public License v3.0（GPL-3.0）** 发布，完整条款见根目录 [LICENSE](LICENSE)。

Copyright (C) 2026 atunverse / MoInk contributors。

下面列出仓库中包含或参考的第三方组件。新增第三方代码或素材前，请先确认其许可与 GPL-3.0 兼容，并同步更新本文件与 `licenses/`。

---

## 1. 思源黑体 Source Han Sans CN Medium

- **使用位置**：`src/font_bitmap.c` —— 由 `tools/gen_font.py` 从 `SourceHanSansCN-Medium.otf` 提取的 **435 个字形轮廓数据**（汉字 + ASCII），用于设备端渲染；字体源文件 `fonts/*.otf` 不入库。
- **版权**：Copyright 2014-2025 Adobe (http://www.adobe.com/), with Reserved Font Name 'Source'. Source is a trademark of Adobe in the United States and/or other countries.
- **许可**：SIL Open Font License, Version 1.1（全文见 [licenses/OFL-1.1.txt](licenses/OFL-1.1.txt)）。
- **说明**：固件只嵌入用到的字形轮廓子集，不单独销售字体；字形的修改与分发遵循 OFL 1.1，不将字体本身以其它许可发布。

## 2. InkSight（datascale-ai/inksight）

- **使用位置**：`src/epd_drv.c` 中的 JDY79668 / JD79665 电子墨水屏初始化、逐行写帧与刷新序列源自社区 InkSight 及其华为 A1 适配（`epd_driver.cpp` / `epd7in3g-A0.cpp`）。
- **版权**：Copyright (c) 2026 datascale-ai
- **许可**：MIT License（全文见 [licenses/InkSight-MIT.txt](licenses/InkSight-MIT.txt)）。

## 3. 仅参考、未包含代码的项目

- **panyihang/3.98Inch-ESP32C3-EPD**：仓库未附 LICENSE。本项目只参考其公开的驱动调试思路（BUSY 下降沿判据、局部刷新思路等），未复制其源代码；如后续需要复制代码，应先取得作者许可。
- **paperlesspaper/epdoptimize**（Apache-2.0）：仅出现在 `docs/archive/` 的评估方案中（该归档目录不在上游仓库中），当前代码未包含其实现；若以后移植其代码，需按 Apache-2.0 保留版权声明与 NOTICE。
- **Cropper.js**（MIT）：早期版本的控制页曾内嵌，当前版本已移除，`page/` 与固件中不再包含其代码。

## 4. 贡献者代码

提交到本项目的 Pull Request 及补丁默认按 GPL-3.0 授权并入本项目；作者保留其贡献的版权。已合并 PR 的贡献者名单见 Git 提交记录。
