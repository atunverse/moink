/* 设备端渲染的「显示面」抽象。
 *
 * 参考项目（panyihang/3.98Inch-ESP32C3-EPD）的 manual_canvas 只依赖三样东西：
 *   DISPLAY_EPD_WIDTH / DISPLAY_EPD_HEIGHT、epd_fb_fill()、epd_fb_set_pixel()。
 * 这里给出同样的接口，把像素落在本项目的 2bpp 四色帧缓冲（fb.c）上，
 * 画布代码因此可以原样复用，不做任何改造。
 *
 * 坐标语义：本项目的 fb 就是「照片成片」的空间（768x552，左上原点，y 向下），
 * 与页面 renderComposite 产出的图像一致；旋转在画布绘制时映射（rotation.c），
 * 输出到面板时再按页面 packIdx 的规则做一次行倒序 + 行内镜像。
 */
#ifndef MOINK_DISPLAY_DRIVER_H
#define MOINK_DISPLAY_DRIVER_H

#include <stdint.h>

#define DISPLAY_EPD_WIDTH   768
#define DISPLAY_EPD_HEIGHT  552

/* 四色索引，与帧格式一致：0 黑 / 1 白 / 2 黄 / 3 红 */
#define EPD_INK_BLACK   0
#define EPD_INK_WHITE   1
#define EPD_INK_YELLOW  2
#define EPD_INK_RED     3

void epd_fb_fill(uint8_t color);
void epd_fb_set_pixel(int32_t x, int32_t y, uint8_t color);

/* 条带渲染：一次只在内存里保留 FB_STRIP_ROWS 行（13 KB），整页重绘多次。
 *
 * 回调的语义：把整页重新画一遍，但只有落在原生行 [y0, y0+rows) 里的像素
 * 会留下（画布用 manual_canvas_clip_rows 限定）。条带内存由 fb.c 管，
 * 回调里不要假设任何一行的数据在两次调用之间还活着。
 *
 * 552 = 8 × 69，整除，没有余量条带；128 KB 帧缓冲因此降到 13 KB，
 * 换来约 92 KB 堆给 WiFi 上传与 OTA。 */
#define FB_STRIP_ROWS   69
typedef void (*fb_strip_fn)(int32_t y0, int32_t rows);

/* 按页面 packFull 的坐标契约（行倒序 + 行内镜像）落成一次整帧刷新（约 30 s）。 */
int fb_render_frame(fb_strip_fn fn);

#endif /* MOINK_DISPLAY_DRIVER_H */
