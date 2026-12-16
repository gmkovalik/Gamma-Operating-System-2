#include "gamma.h"
#include "sound.h"

int mouse_speed = 2;
bool mouse_has_wheel;
static int mods, caps;
static const char map_lo[128] = {
    0, 27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', 8, 9,
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', 13, 0, 'a', 's',
    'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\', 'z', 'x', 'c', 'v',
    'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' '};
static const char map_hi[128] = {
    0, 27, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', 8, 9,
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', 13, 0, 'A', 'S',
    'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0, '|', 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', '<', '>', '?', 0, '*', 0, ' '};

static bool volume_key(int code) {
    char text[32];
    if (code == 0x20) sound_toggle_mute();
    else if (code == 0x2E) sound_set_volume(sound_volume() - 5);
    else if (code == 0x30) sound_set_volume(sound_volume() + 5);
    else return false;
    if (sound_muted()) strlcpy(text, "Sound off", sizeof text);
    else snprintf(text, sizeof text, "Volume %d%%", sound_volume());
    wm_toast(text);
    return true;
}

void input_code(int sc, bool ext, bool rel) {
    if (ext && !rel && volume_key(sc)) return;
    if (sc == 0x2A || sc == 0x36) { if (rel) mods &= ~MOD_SHIFT; else mods |= MOD_SHIFT; return; }
    if (sc == 0x1D) { if (rel) mods &= ~MOD_CTRL; else mods |= MOD_CTRL; return; }
    if (sc == 0x38) { if (rel) mods &= ~MOD_ALT; else mods |= MOD_ALT; return; }
    if (rel) return;
    if (sc == 0x3A) { caps ^= 1; return; }
    int k = 0;
    if (ext) {
        switch (sc) {
        case 0x48: k = K_UP; break; case 0x50: k = K_DOWN; break;
        case 0x4B: k = K_LEFT; break; case 0x4D: k = K_RIGHT; break;
        case 0x47: k = K_HOME; break; case 0x4F: k = K_END; break;
        case 0x49: k = K_PGUP; break; case 0x51: k = K_PGDN; break;
        case 0x52: k = K_INSERT; break; case 0x53: k = K_DELETE; break;
        case 0x1C: k = K_ENTER; break; case 0x35: k = '/'; break;
        case 0x5B: case 0x5C: k = K_GAMMA; break;
        default: return;
        }
    } else if (sc >= 0x3B && sc <= 0x44) k = K_F1 + (sc - 0x3B);
    else if (sc == 0x57) k = K_F11;
    else if (sc == 0x58) k = K_F12;
    else if (sc >= 0x47 && sc <= 0x53) {
        static const char kp[] = "789-456+1230.";
        k = kp[sc - 0x47];
    } else if (sc < 0x3A) {
        bool sh = (mods & MOD_SHIFT) != 0;
        char c = map_lo[sc];
        if (isalpha(c) && caps) sh = !sh;
        k = (u8)(sh ? map_hi[sc] : map_lo[sc]);
        if (!k) return;
    } else return;
    key_t ev = {k, mods};
    wm_key(ev);
}

void input_mouse(int dx, int dy, int buttons, int wheel) {
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    int m = mouse_speed;
    if (ax + ay > 6) m += 1;
    if (ax + ay > 14) m += 1;
    dx = dx * m / 2; dy = dy * m / 2;
    wm_mouse(dx, dy, buttons, wheel);
}

void input_mouse_at(int x, int y, int buttons, int wheel) { wm_mouse(x - wm_mouse_x(), y - wm_mouse_y(), buttons, wheel); }
