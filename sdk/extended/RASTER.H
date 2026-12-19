// Сырой растр 4 бита на точку, старшая половина байта слева.
// Рисуем с начала банка 0. Заранее загрузите туда w*h/2 байт.
// Допускается только чётная ширина. Высоту экрана проверяет pixel.
int raster(int x, int y, int w, int h) {
    int row = 0;
    int col = 0;
    int b = 0;
    int pos = 0;
    int rc = 0;
    if (w < 2) {
        rc = -2;
    }
    if (w > 416) {
        rc = -2;
    }
    if (w % 2 != 0) {
        rc = -2;
    }
    if (h < 1) {
        rc = -2;
    }
    if (rc == 0) {
        if (h > 16384 / w) {
            rc = -2;
        }
    }
    if (rc < 0) {
        h = 0;
    }
    for (row = 0; row < h; row++) {
        for (col = 0; col < w; col = col + 2) {
            b = neon_peek(0, pos);
            if (b < 0) {
                rc = b;
            }
            pos = pos + 1;
            if (rc == 0) {
                rc = neon_pixel(x + col, y + row, b / 16);
            }
            if (rc == 0) {
                rc = neon_pixel(x + col + 1, y + row, b % 16);
            }
            if (rc < 0) {
                col = w;
                row = h;
            }
        }
    }
    return rc;
}
