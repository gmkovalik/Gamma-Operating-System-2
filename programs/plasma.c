#include "gamma.h"

#define W 320
#define H 200

static u32 pixels[W * H];
static int wave[256];

static void make_wave(void) {
    double x = 1, y = 0, step = 6.283185307179586 / 256;
    for (int i = 0; i < 256; i++) {
        wave[i] = (int)(y * 127);
        y += x * step;
        x -= y * step;
    }
}

static int at(int v) { return wave[v & 255]; }
static u32 channel(int v) { v += 128; return (u32)(v < 0 ? 0 : v > 255 ? 255 : v); }

void program(const char *args) {
    (void)args;
    make_wave();
    if (open_window(W, H, "Plasma")) { say("The window could not be opened.\n"); leave(1); }
    for (int t = 0;; t++) {
        gamma_event e;
        while (get_event(&e, 0) == 1) if (e.kind == EVENT_KEY || e.kind == EVENT_DOWN) leave(0);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                int v = (at(x + t) + at(y * 2 - t) + at((x + y) / 2 + t * 2) + at(x - y + t)) / 4;
                pixels[y * W + x] = channel(v) << 16 | channel(at(v + t)) << 8 | channel(-v);
            }
        draw(pixels);
        pause_ms(30);
    }
}
