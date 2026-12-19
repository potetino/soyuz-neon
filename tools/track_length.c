/* Optional host tool. Use the same MIDI reader and tracker scanner as NeonBTL.
   cc -I.../third_party track_length.c .../libargon-xmp.a -o track_length */
#include <stdio.h>
#include <string.h>
#define TML_IMPLEMENTATION
#include "tinysoundfont/tml.h"
#define LIBXMP_STATIC
#include "libxmp-lite/include/libxmp-lite/xmp.h"

int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    const char *ext = strrchr(argv[1], '.');
    unsigned ms = 0;
    if (ext && !strcmp(ext, ".MID")) {
        tml_message *song = tml_load_filename(argv[1]);
        if (!song || !tml_get_info(song, NULL, NULL, NULL, NULL, &ms)) return 2;
        tml_free(song);
    } else {
        struct xmp_frame_info info = {0};
        xmp_context ctx = xmp_create_context();
        if (!ctx || xmp_load_module(ctx, argv[1]) || xmp_start_player(ctx, 48000, 0)) return 3;
        xmp_get_frame_info(ctx, &info);
        if (info.total_time <= 0) return 4;
        ms = info.total_time;
        xmp_end_player(ctx);
        xmp_release_module(ctx);
        xmp_free_context(ctx);
    }
    printf("%u\n", ms);
    return 0;
}
