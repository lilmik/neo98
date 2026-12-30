/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Compare original 2560x1600 emulator or 2520x1680 device captures. Exclude
 * the changing frame marker, timing overlay, system bars and Flutter controls. */
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char *pixels(const char *path, int *width, int *height)
{
    png_image image = {.version = PNG_IMAGE_VERSION};
    if (!png_image_begin_read_from_file(&image, path) ||
        !((image.width == 2560 && image.height == 1600) ||
          (image.width == 2520 && image.height == 1680))) {
        fprintf(stderr, "Expected a 2560x1600 or 2520x1680 PNG: %s\n", path);
        exit(2);
    }
    *width = (int)image.width;
    *height = (int)image.height;
    image.format = PNG_FORMAT_RGB;
    unsigned char *data = malloc(PNG_IMAGE_SIZE(image));
    if (!data || !png_image_finish_read(&image, NULL, data, 0, NULL)) exit(3);
    png_image_free(&image);
    return data;
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "Usage: compare-graphics grid|layers|palette|rgb555|still|browser reference.png actual.png\n");
        return 1;
    }
    int x0 = 448, y0 = 162, x1 = 2112, y1 = 1330;
    if (!strcmp(argv[1], "still")) { y0 = 324; y1 = 1396; }
    else if (!strcmp(argv[1], "browser")) { x0 = 300; y0 = 390; x1 = 2230; y1 = 1290; }
    else if (strcmp(argv[1], "grid") && strcmp(argv[1], "layers") && strcmp(argv[1], "palette") &&
             strcmp(argv[1], "rgb555")) return 1;
    int width, height, actual_width, actual_height;
    unsigned char *a = pixels(argv[2], &width, &height);
    unsigned char *b = pixels(argv[3], &actual_width, &actual_height);
    if (width != actual_width || height != actual_height) {
        fprintf(stderr, "Reference and actual PNG dimensions must match\n");
        free(a);
        free(b);
        return 2;
    }
    if (width == 2520) {
        /* The device has its own letterbox and control heights. Keep the
         * comparison inside the static guest image for each scene. */
        x0 = 460; y0 = 260; x1 = 2060; y1 = 1360;
        if (!strcmp(argv[1], "still")) { y0 = 440; }
        else if (!strcmp(argv[1], "browser")) { x0 = 360; y0 = 440; x1 = 2160; y1 = 1320; }
    }
    unsigned hist[256] = {0};
    unsigned long long absolute = 0;
    unsigned peak = 0, count = 0;
    int min = 255, max = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            unsigned worst = 0;
            for (int i = 3 * (width*y + x), end = i + 3; i < end; ++i) {
                const unsigned d = (unsigned)abs(a[i] - b[i]);
                if (d > worst) worst = d;
                absolute += d;
                if (b[i] < min) min = b[i];
                if (b[i] > max) max = b[i];
            }
            ++hist[worst];
            if (worst > peak) peak = worst;
            ++count;
        }
    }
    printf("%s pixels=%u exact=%u within2=%u within4=%u max=%u MAE=%.6f range=%d..%d\n",
           argv[1], count, hist[0], hist[0] + hist[1] + hist[2],
           hist[0] + hist[1] + hist[2] + hist[3] + hist[4], peak,
           absolute / (3.0 * count), min, max);
    free(a);
    free(b);
    if (min == max) return 4;
    /* Windows' RGB rasterizer and the HAL can round differently on
       interpolation and three successive blends. All display-only
       comparisons (including quantized 555) must match exactly. */
    unsigned limit = !strcmp(argv[1], "layers") ? 4 : !strcmp(argv[1], "grid") ? 1 : 0;
    return peak > limit ? 5 : 0;
}
