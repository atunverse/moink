# 字库源文件说明

`src/font_bitmap.c` 是**生成物**（勿手改），由 `tools/gen_font.py` 从思源黑体轮廓生成。
源字体文件（每档约 8 MB）不入库，按需下载；官方授权 SIL OFL 1.1。

## 下载（默认 Medium）

```
curl -sSL -o fonts/SourceHanSansCN-Medium.otf \
  https://github.com/adobe-fonts/source-han-sans/raw/release/SubsetOTF/CN/SourceHanSansCN-Medium.otf
```

## 重新生成

```bash
python tools/gen_font.py                  # 默认读 fonts/SourceHanSansCN-Medium.otf
python tools/gen_font.py --font fonts/SourceHanSansCN-Bold.otf   # 换字重/换字体
python tools/check_glyphs.py              # 缺字门禁：退出码 0 才算过
```

- **字符集**：脚本自动扫描 `src/*.c` 字符串字面量里出现的全部字符，再加上文件内 `EXTRA` 里的少量补充（全角标点等）。页面（`page/`）文案由手机浏览器字体渲染，不进入本字库。
- **当前规模**：435 个字形（334 汉字 + 95 ASCII + 6 全角标点），对应固件 + 看板文案用字 284 个。
- **em 盒固定**：`UPM=1000 / ASC=940 / DSC=-232 / EM_H=1172`（设计方框比例）。这是 R1.4.3 调出来的关键参数：改用字体自带 hhea 行高盒会让汉字只占 69% 高、看着「矮胖」，并破坏同字号基线；**换字体时不要顺手改回去**。
- **缺字行为**：运行时查不到字形会画空白，不报错也不崩溃；所以新增任何固件文案（包括 `ui.c` 的模板、状态行、天气描述、`EXIT` 字符串）后必须跑 `check_glyphs.py`。
- **原理与约束**：字库只存折线坐标（`FONT_PTS` / `FONT_CONTOURS` / `FONT_GLYPHS`），绘制时扫描线填充；垂直映射统一为 `screen_y = row_y + (ASC - y) * h / EM_H`，任意字号都从同一份轮廓缩放。详见 `docs/CONTRACT.md §9.3`。

## 目录现状

| 文件 | 是否入库 | 说明 |
|---|---|---|
| `fonts/README.md` | 是 | 本文件 |
| `fonts/*.otf` | 否（`.gitignore`） | 源字体，体积大 |
| `src/font_bitmap.c` | 是 | 生成物，编译进固件 |
