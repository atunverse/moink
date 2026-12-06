# 字库源文件不入库（思源黑体 8 MB/档，官方 SIL OFL 授权，直接下载）

`gen_font.py` 需要 `fonts/SourceHanSansCN-Medium.otf`：

```
curl -sSL -o fonts/SourceHanSansCN-Medium.otf \
  https://github.com/adobe-fonts/source-han-sans/raw/release/SubsetOTF/CN/SourceHanSansCN-Medium.otf
```

换字重只需 `python tools/gen_font.py --font fonts/SourceHanSansCN-Bold.otf`。
