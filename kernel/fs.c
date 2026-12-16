#include "gamma.h"

file_t fs_files[FS_MAX];

static const char *folder_name(int f) { return f == FS_SYSTEM ? "system" : f == FS_GPLUS ? "gplus" : "docs"; }

static bool split(const char *path, int *folder, const char **name) {
    if (starts_with(path, "docs/")) { *folder = FS_DOCS; *name = path + 5; }
    else if (starts_with(path, "system/")) { *folder = FS_SYSTEM; *name = path + 7; }
    else if (starts_with(path, "gplus/")) { *folder = FS_GPLUS; *name = path + 6; }
    else { *folder = FS_DOCS; *name = path; }
    return **name != 0;
}

static const char *problem = "";
const char *fs_error(void) { return problem; }
static void *refuse(const char *why) { problem = why; return NULL; }

void fs_path(file_t *f, char *out, int n) { snprintf(out, n, "%s/%s", folder_name(f->folder), f->name); }

file_t *fs_find(const char *path) {
    int folder;
    const char *name;
    if (!split(path, &folder, &name)) return NULL;
    for (int i = 0; i < FS_MAX; i++)
        if (fs_files[i].used && fs_files[i].folder == folder && !strcasecmp(fs_files[i].name, name)) return &fs_files[i];
    return NULL;
}

static bool good_name(const char *name) {
    for (const char *p = name; *p; p++) if ((u8)*p < ' ' || *p == 127 || strchr("/\\:*?\"<>|", *p)) return false;
    char last = name[strlen(name) - 1];
    return name[0] != '.' && name[0] != ' ' && last != '.' && last != ' ';
}

bool fs_private(const char *path) {
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    return !strcasecmp(name, "settings.txt") || !strcasecmp(name, "wifi-networks.txt");
}

bool fs_runs(const char *path) { return ends_with_ci(path, ".app") || ends_with_ci(path, ".gp") || ends_with_ci(path, ".sh"); }

file_t *fs_write(const char *path, const char *data, u32 size) {
    int folder;
    const char *name;
    if (!split(path, &folder, &name)) return refuse("the file needs a name");
    if (strlen(name) >= sizeof fs_files[0].name) return refuse("the name is too long (63 letters at most)");
    if (!good_name(name)) return refuse("a name cannot contain / \\ : * ? \" < > | or start with a dot");
    file_t *f = fs_find(path);
    if (f && f->readonly) return refuse("that file is part of the system");
    char *copy = memory_spare(size) ? kmalloc_try((usize)size + 1) : NULL;
    if (!copy) return refuse("there is not enough memory");
    memcpy(copy, data, size);
    copy[size] = 0;
    if (!f) {
        for (int i = 0; i < FS_MAX; i++) if (!fs_files[i].used) { f = &fs_files[i]; break; }
        if (!f) { kfree(copy); return refuse("there are too many files"); }
        memset(f, 0, sizeof *f);
        f->used = true;
        f->folder = folder;
        strlcpy(f->name, name, sizeof f->name);
    }
    kfree(f->data);
    f->data = copy;
    f->cap = size + 1;
    f->size = size;
    if (folder == FS_DOCS && !storage_save(f->name, f->data, size)) return refuse("the disk could not be written; the file is only in memory until you shut down");
    return f;
}

bool fs_delete(const char *path) {
    file_t *f = fs_find(path);
    if (!f || f->readonly) return false;
    if (f->folder == FS_DOCS && !storage_remove(f->name)) { problem = "the disk could not be written"; return false; }
    kfree(f->data);
    memset(f, 0, sizeof *f);
    return true;
}

static void builtin(const char *path, const char *text, bool ro) {
    file_t *f = fs_write(path, text, strlen(text));
    if (f) f->readonly = ro;
}

static const char page_home[] =
    "<html><head><title>Welcome to Gamma 2</title></head><body>"
    "<h1>Welcome to Gamma 2</h1>"
    "<p><i>A small, fast operating system for PCs, from old ThinkPads to new ones, and for the Raspberry Pi 5.</i></p><hr>"
    "<form action=\"https://html.duckduckgo.com/html/\" method=\"get\">"
    "<p><input name=\"q\" size=\"44\" placeholder=\"Search the web with DuckDuckGo\"> <input type=\"submit\" value=\"Search\"></p></form>"
    "<h2>Getting started</h2>"
    "<p>Everything on the desktop is an <b>object</b>. Double-click an object to open it, and "
    "click it with the <b>right</b> mouse button for its menu. Drag objects to arrange them.</p>"
    "<ul>"
    "<li>Read the <a href=\"gamma:guide\">Gamma 2 Guide</a></li>"
    "<li>See <a href=\"gamma:system\">what this computer has</a></li>"
    "<li>Try a <a href=\"gamma:sample\">sample page</a> that shows what this browser can display</li>"
    "<li>Write your own page in <b>Notes</b>, save it with a name ending in <code>.html</code>, "
    "and open it here from the <b>Documents</b> folder</li>"
    "</ul>"
    "<h2>The top bar</h2>"
    "<p>The <b>&Gamma;/2</b> button opens every program. The button next to it is the "
    "<b>Window List</b>. Then come the tray buttons; the <b>1</b> button switches to a second tray. "
    "At the right are the network button, the CPU meter, the clock and the <b>Shut down</b> button.</p>"
    "</body></html>";

#if defined(__aarch64__)
#define INSTALL_HELP
#else
#define INSTALL_HELP \
    "<p><b>Installing.</b> Start Gamma 2 from the USB stick and choose <b>Install Gamma 2</b> in the &Gamma;/2 menu. Choose the disk of the computer, then <b>Erase</b>. " \
    "Everything on that disk is deleted, Windows included. Afterwards take the stick out and restart. <b>Update</b> replaces an older Gamma 2 and keeps its Documents.</p>"
#endif
static const char page_guide[] =
    "<html><head><title>Gamma 2 Guide</title></head><body>"
    "<h1>Gamma 2 Guide</h1>"
    "<p>This guide explains how to use Gamma 2.</p>"
    "<h2>Objects and folders</h2>"
    "<p>The desktop holds objects: programs, folders and the Shredder.</p>"
    "<ul><li><b>Double-click</b> an object to open it.</li>"
    "<li><b>Right-click</b> an object for its menu.</li>"
    "<li><b>Right-click</b> the desktop for the desktop menu (Window list, Arrange icons, Settings, Shut down).</li>"
    "<li>Drag a file from a folder onto the <b>Shredder</b> to delete it.</li></ul>"
    "<h2>Windows</h2>"
    "<ul><li>The small button at the left of each title bar is the <b>system menu</b>. Double-click it to close the window.</li>"
    "<li>The buttons at the right <b>fold</b> the window into its title bar, <b>maximize</b> it and <b>close</b> it.</li>"
    "<li>Double-click a title bar to maximize or restore the window.</li>"
    "<li>Drag a window's edges to change its size.</li></ul>"
    "<h2>Keys</h2>"
    "<table>"
    "<tr><td><b>Ctrl+Esc</b></td><td>Window List</td></tr>"
    "<tr><td><b>Windows key</b></td><td>the &Gamma;/2 menu</td></tr>"
    "<tr><td><b>Alt+Tab</b></td><td>next window</td></tr>"
    "<tr><td><b>Alt+F4</b></td><td>close the window</td></tr>"
    "<tr><td><b>Middle button</b> on the desktop</td><td>Window List</td></tr>"
    "</table>"
    "<h2>Programs</h2>"
    "<ul><li><b>Browser</b> shows web pages. Type an address, such as <code>example.com</code> or <code>docs/mypage.html</code>, "
    "or type any words to search the web with DuckDuckGo.</li>"
    "<li><b>Apps</b> has everything written in G+: Writer, Sheets, Slides, Calendar, Chess, Solitaire and more. <b>Get more</b> shows apps on the Internet. "
    "Press <b>Install</b> or <b>Update</b>, and the app is kept in Documents. <b>Add icon</b> puts an app on the desktop. To do the same with a file, drag it from its folder to the desktop.</li>"
    "<li><b>Notes</b> edits text. Ctrl+S saves.</li>"
    "<li><b>Terminal</b> runs gsh, the Gamma Shell, which works much like Bash. Type <code>help</code> to list the commands.</li>"
    "<li><b>G+ Editor</b> is where you write programs in G+, Gamma's own language.</li>"
    "<li><b>Network</b> shows your cable and the wireless networks, and connects to the one you choose. Its button is at the top right, beside the CPU meter: a screen means cable, bars mean Wi-Fi, a red cross means no connection.</li>"
    "<li><b>Devices</b>, in the &Gamma;/2 menu, lists the parts of your computer, from the TrackPoint to the sound card, and tells which of them work. <b>Find driver</b> looks for a missing one.</li>"
    "<li><b>Calculator</b>, <b>Paint</b> and <b>Settings</b> do what their names say. Settings also has the wallpapers. A picture that you keep in Documents can be one too.</li>"
    "<li>Files ending in <code>.app</code> in the System folder are separate programs, such as Plasma. Each one runs in memory of its own, so a program that fails cannot damage Gamma 2.</li></ul>"
    "<h2>Good to know</h2>"
    "<p><b>Saving.</b> Your Documents are kept in the folder GAMMA\\DOCS on the disk Gamma 2 started from (or another FAT disk: "
    "type <code>disks</code> and <code>usedisk</code> in the Terminal). If no such disk is found, files stay in memory only.</p>"
    "<p><b>Accounts.</b> An account gives you a password and encrypts your Documents. Make one at the first start or in Settings, Accounts. A lost password means lost files: nobody can reset it. "
    "Gamma 2 locks itself after ten minutes; <b>Lock</b> and <b>Log out</b> are in the &Gamma;/2 menu.</p>"
    "<p><b>Separate programs</b> can use only their own files. When one wants another file, Gamma 2 asks you first. If you do not know why it wants the file, say no.</p>"
    "<p><b>USB.</b> You can plug in keyboards, mice, hubs, FAT disks and network adapters at any time. A phone that shares its connection over the cable works if it appears as an RNDIS or CDC-ECM adapter. Type <code>lsusb</code> in the Terminal to list what is connected.</p>"
    "<p><b>Sound.</b> Set the volume in Settings or with the volume keys. Gamma 2 plays short sounds when it starts, asks or tells you something; <b>System sounds</b> in Settings turns them off. Open a <code>.wav</code> file, or choose <b>Sounds</b> in the &Gamma;/2 menu, to use the sound player. Other sound files do not play.</p>"
    "<p><b>Battery and Rest.</b> On a laptop the charge is shown beside the CPU meter. <b>Rest</b>, in the &Gamma;/2 menu, turns the picture black and lets the processor idle until you press a key. "
    "The computer stays on and still uses power, so shut it down before you put it away.</p>"
    "<p><b>Wi-Fi.</b> Gamma 2 can use Intel PRO/Wireless 2200BG and 2915ABG cards, with open networks or WPA2 passwords. These cards need a file from Intel, <code>ipw2200-bss.fw</code>. "
    "Connect a network cable once, open <b>Network</b> and press <b>Install driver</b>. Without a cable, copy the file to a USB stick, plug it in and press the same button. "
    "Newer Wi-Fi cards do not work; use a cable or a USB network adapter.</p>"
    "<p><b>Drivers.</b> Drivers for Windows or Linux do not work in Gamma 2. Nearly all of its drivers are built in, and new ones come with new versions of Gamma 2.</p>"
    INSTALL_HELP
    "<p><b>Cable.</b> With a network cable and a supported card (Intel PRO/1000, Realtek RTL8139 or Broadcom 440x) or a USB adapter, Gamma 2 gets an address by itself "
    "and the Browser opens web pages, including encrypted <code>https://</code> pages (TLS 1.3, with Gamma's own encryption code). "
    "The Browser shows pictures (PNG, JPEG, GIF, BMP) and styles, fills in forms and runs JavaScript. It does not play video or sound, and it forgets cookies and stored data when the computer is turned off. "
    "Type <code>ifconfig</code> in the Terminal to see the network.</p>"
    "<p><a href=\"gamma:home\">Back to the start page</a></p>"
    "</body></html>";

static const char page_sample[] =
    "<html><head><title>Sample page</title></head><body>"
    "<h1>Sample page</h1>"
    "<p>This page shows the parts of HTML that the Gamma 2 Browser understands.</p>"
    "<h2>Text</h2>"
    "<p>Text can be <b>bold</b>, <i>italic</i>, <u>underlined</u> or <code>code</code>. "
    "<font color=\"#a02020\">Colored text</font> works too. A long paragraph wraps to the width of "
    "the window, so try making the window narrower and wider to watch it reflow.</p>"
    "<blockquote>A blockquote is indented from both sides.</blockquote>"
    "<h3>A third-level heading</h3>"
    "<ol><li>Numbered lists</li><li>count by themselves</li><li>like this</li></ol>"
    "<ul><li>Bullet lists</li><li>work as well<ul><li>and can be nested</li></ul></li></ul>"
    "<pre>Preformatted text\n  keeps   its spacing\n    and line breaks.</pre>"
    "<center>Centered text</center>"
    "<hr>"
    "<table border=1><tr><th>Edition</th><th>Starts with</th></tr>"
    "<tr><td>32-bit</td><td>BIOS</td></tr><tr><td>64-bit</td><td>UEFI</td></tr></table>"
    "<p><a href=\"gamma:home\">Back to the start page</a></p>"
    "</body></html>";

static const char doc_readme[] =
    "Welcome to Gamma 2.\n\n"
    "This is the Documents folder. Files you save in Notes or Paint appear here.\n"
    "Double-click a file to open it. Drag a file onto the Shredder to delete it.\n\n"
    "When Gamma 2 finds its disk, it keeps this folder there, in GAMMA\\DOCS.\n"
    "Type  df  in the Terminal to see where your files are kept. If it says\n"
    "memory only, they are gone after you shut down.\n";

static const char doc_mypage[] =
    "<html><head><title>My first page</title></head>\n<body>\n"
    "<h1>My first page</h1>\n"
    "<p>Edit this file in <b>Notes</b>, save it with Ctrl+S,\n"
    "then reload it in the <b>Browser</b>.</p>\n"
    "<ul>\n<li>one</li>\n<li>two</li>\n<li>three</li>\n</ul>\n"
    "<p><a href=\"gamma:home\">Gamma 2 start page</a></p>\n"
    "</body>\n</html>\n";

void fs_init(void) {
    extern const char *const gp_builtin_files[][2];
    for (int i = 0; gp_builtin_files[i][0]; i++) builtin(gp_builtin_files[i][0], gp_builtin_files[i][1], true);
    builtin("system/home.html", page_home, true);
    builtin("system/guide.html", page_guide, true);
    builtin("system/sample.html", page_sample, true);
    builtin("system/license.txt",
            "Gamma 2 includes these fonts:\n"
            "Noto Sans and Noto Serif, SIL Open Font License 1.1.\n"
            "DejaVu Sans Mono, Bitstream Vera license.\n", true);
    for (const program_t *p = programs; p->path; p++) {
        file_t *f = fs_write(p->path, (const char *)p->data, p->size);
        if (f) f->readonly = true;
    }
    builtin("docs/readme.txt", doc_readme, false);
    builtin("docs/mypage.html", doc_mypage, false);
}
