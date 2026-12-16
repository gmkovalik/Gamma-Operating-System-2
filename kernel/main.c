#include "proc.h"
#include "accounts.h"
#include "usb.h"
#include "acpi.h"
#include "sound.h"

void cpu_check_timer(void);

#ifndef DEMO_SCENE
#define DEMO_SCENE 0
#endif

static void place(int x, int y, int w, int h) {
    window_t *win = wm_focused();
    if (!win) return;
    win->x = x; win->y = y;
    if (w) win->w = w;
    if (h) win->h = h;
    wm_invalidate(R(0, 0, scr_w, scr_h));
}

void gsh_feed(const char *line);

#ifdef TEST_COMMANDS
#ifndef TEST_TOP
#define TEST_TOP 40
#endif
static const char test_commands[] = {
#embed "../build/test_commands.txt"
    , 0};

static void run_tests(void) {
    app_console();
    place(8, TEST_TOP, 760, 520);
    for (const char *s = test_commands; *s;) {
        char line[256];
        int n = strcspn(s, "\n");
        snprintf(line, sizeof line, "%.*s", n, s);
        serial_text("$ ");
        serial_text(line);
        serial_text("\n");
        gsh_feed(line);
        s += n + (s[n] == '\n');
    }
    serial_text("TESTS ENDED\n");
}
#endif

static void demo(int scene) {
    switch (scene) {
    case 1: app_browser("gamma:home"); break;
    case 2:
        app_files(FS_DOCS); place(100, 40, 400, 250);
        app_console(); place(100, 300, 500, 330);
        app_notes("docs/mypage.html"); place(510, 40, 500, 450);
        break;
    case 3:
        app_calc(); place(100, 40, 0, 0);
        app_settings(); place(370, 40, 0, 0);
        app_paint(); place(100, 400, 560, 360);
        app_about(); place(610, 400, 0, 0);
        break;
    case 4: app_browser("gamma:sample"); place(100, 40, 560, 600); app_files(FS_SYSTEM); place(670, 40, 340, 300); break;
    case 5: break;
    case 6:
        app_gplus("gplus/snake.gp"); place(10, 40, 600, 470);
        gp_run_file("gplus/snake.gp"); place(620, 40, 0, 0);
        gp_run_file("gplus/noughts.gp"); place(10, 520, 0, 0);
        gp_run_file("gplus/clock.gp"); place(360, 520, 0, 0);
        gp_run_file("gplus/counter.gp"); place(870, 560, 0, 0);
        break;
    case 7:
        app_console(); place(8, 40, 640, 720);
        gsh_feed("gfetch");
        gsh_feed("cd /gplus && ls *.gp | head -5");
        gsh_feed("grep -c say *.gp | sort -n | tail -1; echo \"$(ls | wc -l) files here\"");
        gsh_feed("cd ~; for n in 1 2 3; do echo \"line $n: $((n * n))\"; done > squares.txt; cat squares.txt");
        gsh_feed("g+ 6 * 7 + 0.5");
        gsh_feed("g+ 'for i from 1 to 3; say \"line \" + text(i * 11); end'");
        gsh_feed("greet() { echo \"Hi, ${1:-friend}!\"; }; greet; greet Ada");
        gsh_feed("[ -f squares.txt ] && echo yes || echo no; nosuchcmd");
        gsh_feed("sh hello.sh Gamma");
        app_gplus("gplus/clock.gp"); place(560, 330, 456, 400);
        break;
    case 9: app_console(); place(20, 40, 720, 320); gsh_feed("gfetch"); break;
    case 8:
        app_browser("gamma:gplus"); place(10, 40, 600, 700);
        gp_run_file("gplus/sketch.gp"); place(620, 40, 0, 0);
        break;
    }
}

#define STACK_SIZE (4u << 20)
static u8 *stack;

static void start(void) {
    time_init();
    gfx_init();
    splash_show();
    u64 start = now_ms();
    cpu_init();
    acpi_find();
    paging_init();
    paging_guard(stack);
    splash_step("the processor");
    cpu_check_timer();
    input_init();
    splash_step("the keyboard and mouse");
    fs_init();
    pci_init();
    klog("pci: %d devices", pci_count);
    acpi_init();
    disk_init();
    usb_init();
    storage_init();
    net_init();
    sound_init();
    splash_step("the disks");
    wallpaper_init();
    splash_step("the desktop");
    while (now_ms() - start < 900) cpu_idle();
    wm_init();
#ifdef TEST_COMMANDS
    run_tests();
    wm_run();
#endif
    if (DEMO_SCENE) demo(DEMO_SCENE);
    else if (!login_start()) wm_enter();
    wm_run();
}

__attribute__((no_stack_protector)) void kernel_main(void) {
    heap_init(boot.heap_base, boot.heap_size);
    stack_guard_new();
    stack = kmalloc_aligned(STACK_SIZE + PAGE, PAGE);
    run_on_stack(stack + PAGE + STACK_SIZE, start);
}
