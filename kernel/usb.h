#pragma once
#include "gamma.h"

enum { USB_LOW = 1, USB_FULL, USB_HIGH, USB_SUPER };
enum { USB_CONTROL, USB_ISO, USB_BULK, USB_INTERRUPT };
enum { USB_FAILED = -1, USB_STALLED = -2, USB_WAITING = -3 };

#define USB_IN 0x80
#define USB_TRANSFER_MAX 16384
#define PAGE_BYTES 4096
#define USB_PORTS 32
#define USB_FUNCTIONS 8
#define USB_TRIES 3

#define REQ_CLEAR_FEATURE 1
#define REQ_SET_FEATURE 3
#define REQ_SET_ADDRESS 5
#define REQ_DESCRIPTOR 6
#define REQ_SET_CONFIG 9
#define REQ_SET_INTERFACE 11

enum { DESC_DEVICE = 1, DESC_CONFIG, DESC_STRING, DESC_INTERFACE, DESC_ENDPOINT, DESC_HID = 0x21, DESC_REPORT, DESC_CLASS = 0x24 };

typedef struct __attribute__((packed)) { u8 type, request; u16 value, index, length; } usb_setup_t;

typedef struct usb_dev usb_dev_t;
typedef struct {
    usb_dev_t *dev;
    u8 address, kind, interval;
    u16 packet;
    void *hc;
} usb_pipe_t;

typedef struct usb_host {
    const struct usb_host_ops *ops;
    void *hc;
    char name[8];
    int ports;
    usb_dev_t *at[USB_PORTS];
    u8 tries[USB_PORTS];
    u32 used[4];
} usb_host_t;

typedef struct usb_host_ops {
    int (*port)(usb_host_t *h, int port);
    bool (*attach)(usb_dev_t *d);
    bool (*packet_size)(usb_dev_t *d);
    void (*detach)(usb_dev_t *d);
    bool (*make_hub)(usb_dev_t *d, int ports, int think);
    int (*control)(usb_dev_t *d, const usb_setup_t *s, void *data);
    bool (*open)(usb_pipe_t *p);
    void (*close)(usb_pipe_t *p);
    bool (*submit)(usb_pipe_t *p, void *data, int len);
    int (*poll)(usb_pipe_t *p);
    void (*cancel)(usb_pipe_t *p);
} usb_host_ops_t;

typedef struct {
    void *state;
    void (*poll)(void *state);
    void (*gone)(void *state);
} usb_function_t;

struct usb_dev {
    usb_host_t *host;
    void *hc;
    usb_dev_t *hub, *splitter;
    int splitter_port, root_port, depth;
    u32 route;
    u8 speed, address, config;
    u16 packet0, vendor, product;
    char name[48];
    u8 *desc;
    int desc_len;
    usb_function_t functions[USB_FUNCTIONS];
    int nfunctions;
};

typedef struct { const u8 *at; int left; u8 number, alt, cls, sub, protocol; } usb_interface_t;

void usb_init(void);
void usb_poll(void);
int usb_list(int i, const usb_dev_t **out);
const char *usb_speed_name(int speed);

usb_host_t *usb_add_host(const usb_host_ops_t *ops, void *hc, const char *name, int ports);
usb_dev_t *usb_attach(usb_host_t *h, usb_dev_t *hub, int port, int speed);
void usb_detach(usb_dev_t *d);

int usb_ask(usb_dev_t *d, u8 type, u8 request, u16 value, u16 index, void *data, u16 len);
int usb_move(usb_pipe_t *p, void *data, int len, u32 timeout_ms);
bool usb_submit(usb_pipe_t *p, void *data, int len);
int usb_result(usb_pipe_t *p);
bool usb_clear_stall(usb_pipe_t *p);
usb_pipe_t *usb_pipe(usb_dev_t *d, const usb_interface_t *from, int kind, int direction);
void usb_pipe_free(usb_pipe_t *p);
bool usb_next_interface(const usb_dev_t *d, usb_interface_t *it);
const u8 *usb_class_desc(const usb_interface_t *it, int type, int sub);
void usb_string(usb_dev_t *d, int index, char *out, int n);
bool usb_function(usb_dev_t *d, void *state, void (*poll)(void *), void (*gone)(void *));

bool hid_start(usb_dev_t *d, const usb_interface_t *it);
bool usbdisk_start(usb_dev_t *d, const usb_interface_t *it);
bool usbnet_start(usb_dev_t *d, const usb_interface_t *it);

void xhci_init(pci_dev_t *p);
bool xhci_start(u64 base, u64 dma_base);
void ehci_init(pci_dev_t *p);
void uhci_init(pci_dev_t *p);
