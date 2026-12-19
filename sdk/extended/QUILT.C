#include "neon.h"
#include "RASTER.H"
#include "CTYPE.H"
// Обе библиотеки и пример помещаются в 16 ячеек NCC.
// Каждая пара соседних точек имеет цвета 3 и 14 (байт 62).
int main(void) {
    int i = 0;
    int rc = neon_banks(1);
    int key = 0;
    if (rc == 0) {
        for (i = 0; i < 64; i++) {
            neon_poke(0, i, 62);
        }
        rc = neon_screen(1);
        if (rc == 0) {
            neon_text(112, 48, 15, "РАСТР 16 X 8    ВК: ВЫХОД");
            rc = raster(200, 70, 16, 8);
            while (key == 0) {
                key = neon_key();
            }
            neon_screen(0);
        }
        neon_banks(0);
    }
    neon_print("RASTER = ");
    neon_number(rc);
    i = toupper(97);
    i = tolower(i);
    i = i + isspace(32);
    i = i + isdigit(48);
    neon_print("ASCII = ");
    neon_number(i);
    return 0;
}
