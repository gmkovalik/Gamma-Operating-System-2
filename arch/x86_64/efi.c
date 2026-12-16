#include "../../kernel/gamma.h"

int _fltused = 1;

bootinfo_t boot;
void kernel_main(void);

typedef u64 EFI_STATUS;
typedef void *EFI_HANDLE;
typedef struct { u32 a; u16 b, c; u8 d[8]; } efi_guid;
typedef struct { u64 sig; u32 rev, hsize, crc, res; } efi_hdr;

typedef struct text_out {
    void *reset;
    EFI_STATUS (*output)(struct text_out *, u16 *);
} text_out;

typedef struct {
    efi_hdr h;
    void *RaiseTPL, *RestoreTPL;
    void *AllocatePages, *FreePages;
    EFI_STATUS (*GetMemoryMap)(u64 *size, void *map, u64 *key, u64 *dsize, u32 *ver);
    void *AllocatePool, *FreePool;
    void *CreateEvent, *SetTimer, *WaitForEvent, *SignalEvent, *CloseEvent, *CheckEvent;
    void *InstallProtocolInterface, *ReinstallProtocolInterface, *UninstallProtocolInterface;
    void *HandleProtocol, *Reserved, *RegisterProtocolNotify, *LocateHandle, *LocateDevicePath;
    void *InstallConfigurationTable;
    void *LoadImage, *StartImage, *Exit, *UnloadImage;
    EFI_STATUS (*ExitBootServices)(EFI_HANDLE, u64);
    void *GetNextMonotonicCount;
    EFI_STATUS (*Stall)(u64);
    EFI_STATUS (*SetWatchdogTimer)(u64, u64, u64, u16 *);
    void *ConnectController, *DisconnectController;
    void *OpenProtocol, *CloseProtocol, *OpenProtocolInformation;
    void *ProtocolsPerHandle, *LocateHandleBuffer;
    EFI_STATUS (*LocateProtocol)(efi_guid *, void *, void **);
} efi_bs;

typedef struct { efi_guid guid; void *table; } efi_cfg;
typedef struct {
    efi_hdr h;
    u16 *vendor;
    u32 fwrev;
    void *conin_h, *conin, *conout_h;
    text_out *conout;
    void *err_h, *err;
    void *rt;
    efi_bs *bs;
    u64 ntables;
    efi_cfg *tables;
} efi_st;

typedef struct {
    u32 version, hres, vres, format;
    u32 rmask, gmask, bmask, xmask;
    u32 ppsl;
} gop_info;
typedef struct {
    u32 max_mode, mode;
    gop_info *info;
    u64 info_size;
    u64 fb_base, fb_size;
} gop_mode;
typedef struct gop {
    EFI_STATUS (*QueryMode)(struct gop *, u32, u64 *, gop_info **);
    EFI_STATUS (*SetMode)(struct gop *, u32);
    void *Blt;
    gop_mode *mode;
} gop_t;

static efi_guid GOP_GUID = {0x9042a9de, 0x23dc, 0x4a38, {0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a}};
static efi_guid ACPI2_GUID = {0x8868e871, 0xe4f1, 0x11d3, {0xbc, 0x22, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81}};
static efi_guid ACPI1_GUID = {0xeb9d2d30, 0x2d88, 0x11d3, {0x9a, 0x16, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d}};

static efi_st *ST;
static u8 mmap[65536];

static void say(const char *s) {
    u16 buf[128];
    int i = 0;
    while (*s && i < 126) { if (*s == '\n') buf[i++] = '\r'; buf[i++] = (u8)*s++; }
    buf[i] = 0;
    ST->conout->output(ST->conout, buf);
}

static int bitpos(u32 m) { int p = 0; if (!m) return 0; while (!(m & 1)) { m >>= 1; p++; } return p; }
static int bitsize(u32 m) { int s = 0; while (m && !(m & 1)) m >>= 1; while (m & 1) { m >>= 1; s++; } return s; }

static bool mode_ok(gop_info *i) {
    return i->format <= 2 && i->hres >= 800 && i->vres >= 600 && i->hres <= 1920 && i->vres <= 1200;
}

EFI_STATUS EfiMain(EFI_HANDLE image, efi_st *st) {
    ST = st;
    efi_bs *bs = st->bs;
    bs->SetWatchdogTimer(0, 0, 0, NULL);
    say("Gamma 2 64-bit is starting...\n");

    gop_t *gop = NULL;
    if (bs->LocateProtocol(&GOP_GUID, NULL, (void **)&gop) || !gop) {
        say("No graphics output found. Gamma needs a UEFI graphics adapter.\n");
        for (;;) bs->Stall(1000000);
    }
    gop_info *cur = gop->mode->info;
    if (!mode_ok(cur)) {
        u32 best = 0xFFFFFFFF;
        u64 best_area = 0;
        for (u32 m = 0; m < gop->mode->max_mode; m++) {
            gop_info *in; u64 sz;
            if (gop->QueryMode(gop, m, &sz, &in)) continue;
            if (!mode_ok(in)) continue;
            u64 area = (u64)in->hres * in->vres;
            if (area > best_area) { best_area = area; best = m; }
        }
        if (best != 0xFFFFFFFF) gop->SetMode(gop, best);
    }
    gop_info *in = gop->mode->info;
    boot.fb_addr = gop->mode->fb_base;
    boot.fb_w = in->hres;
    boot.fb_h = in->vres;
    boot.fb_bpp = 32;
    boot.fb_pitch = in->ppsl * 4;
    if (in->format == 0) { boot.r_pos = 0; boot.g_pos = 8; boot.b_pos = 16; boot.r_size = boot.g_size = boot.b_size = 8; }
    else if (in->format == 1) { boot.r_pos = 16; boot.g_pos = 8; boot.b_pos = 0; boot.r_size = boot.g_size = boot.b_size = 8; }
    else {
        boot.r_pos = bitpos(in->rmask); boot.r_size = bitsize(in->rmask);
        boot.g_pos = bitpos(in->gmask); boot.g_size = bitsize(in->gmask);
        boot.b_pos = bitpos(in->bmask); boot.b_size = bitsize(in->bmask);
    }

    for (u64 i = 0; i < st->ntables; i++) {
        if (!memcmp(&st->tables[i].guid, &ACPI2_GUID, 16)) { boot.acpi_rsdp = (uptr)st->tables[i].table; break; }
        if (!memcmp(&st->tables[i].guid, &ACPI1_GUID, 16)) boot.acpi_rsdp = (uptr)st->tables[i].table;
    }

    u64 t0 = rdtsc();
    bs->Stall(50000);
    boot.tsc_per_ms = (rdtsc() - t0) / 50;
    boot.efi_rt = st->rt;
    boot.firmware = "UEFI";

    u64 size, key, dsize;
    u32 ver;
    EFI_STATUS s = 1;
    for (int tries = 0; tries < 3 && s; tries++) {
        size = sizeof(mmap);
        if (bs->GetMemoryMap(&size, mmap, &key, &dsize, &ver)) continue;
        s = bs->ExitBootServices(image, key);
    }
    if (s) { say("Could not leave boot services.\n"); for (;;) {} }
    cli();

    u64 best_base = 0, best_size = 0, total = 0;
    for (u64 off = 0; off + dsize <= size; off += dsize) {
        u8 *d = mmap + off;
        u32 type = *(u32 *)d;
        u64 phys = *(u64 *)(d + 8), pages = *(u64 *)(d + 24);
        u64 len = pages * 4096;
        if (type == 1 || type == 2 || type == 3 || type == 4 || type == 7) total += len;
        if (type == 7 && phys >= 0x100000 && len > best_size) { best_base = phys; best_size = len; }
    }
    boot.heap_base = best_base;
    boot.heap_size = best_size;
    boot.total_mem = total;
    kernel_main();
    for (;;) hlt();
}
