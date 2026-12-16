#include "gamma.h"
#include "crypto.h"

void final_screen(const char *line1, const char *line2) {
    if (!bb) return;
    gfx_set_clip(R(0, 0, scr_w, scr_h));
    gfx_fill(0, 0, scr_w, scr_h, 0x161512);
    gfx_mask(&logo_big, (scr_w - logo_big.w) / 2, scr_h / 2 - 150, C_LOGO);
    gfx_text_center(&font_h2, 0, scr_h / 2 + 10, scr_w, line1, 0xEDE6D3);
    gfx_text_center(&font_ui, 0, scr_h / 2 + 46, scr_w, line2, 0x9A9384);
    gfx_set_cursor(-100, -100, CUR_NONE);
    gfx_present(R(0, 0, scr_w, scr_h));
}

#if defined(__x86_64__)
#define stack_guard __security_cookie
#else
#define stack_guard __stack_chk_guard
#endif
uptr stack_guard = 0x5A17C0DE;

__attribute__((no_stack_protector)) void stack_guard_new(void) {
    uptr fresh;
    rng_seed(&boot, sizeof boot);
    rng_bytes((u8 *)&fresh, sizeof fresh);
    stack_guard = fresh;
}

static void guard_broken(void) { panic("A part of the kernel wrote past the end of its memory."); }
#if defined(__x86_64__)
void __security_check_cookie(uptr seen) { if (seen != stack_guard) guard_broken(); }
#else
void __stack_chk_fail(void) { guard_broken(); }
#endif

void panic(const char *msg) {
    cli();
    serial_text("PANIC: ");
    serial_text(msg);
    serial_text("\n");
    if (bb) {
        int w = 560, h = 170, x = (scr_w - w) / 2, y = (scr_h - h) / 2;
        gfx_set_clip(R(0, 0, scr_w, scr_h));
        gfx_fill(x + 4, y + 4, w, h, 0x000000);
        gfx_fill(x, y, w, h, C_PAPER);
        gfx_rect(x, y, w, h, C_INK);
        gfx_fill(x + 1, y + 1, w - 2, TITLE_H, 0x7A2A1E);
        gfx_text(&font_bold, x + 10, y + 3, "Gamma stopped", 0xFFFFFF);
        gfx_mask(&logo_mid, x + 20, y + 44, 0x7A2A1E);
        gfx_text(&font_bold, x + 80, y + 44, "Something went wrong inside the kernel.", C_INK);
        gfx_text(&font_ui, x + 80, y + 70, msg, C_INK);
        gfx_text(&font_ui, x + 80, y + 120, "Press the power button to turn the computer off, then start it again.", C_DARK);
        gfx_set_cursor(-100, -100, CUR_NONE);
        gfx_present(R(0, 0, scr_w, scr_h));
    }
    for (;;) hlt();
}
