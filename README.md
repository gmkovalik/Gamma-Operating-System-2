# Gamma 2

Gamma 2 is an operating system for PCs and the Raspberry Pi 5 with its own kernel, desktop, network code and browser. [ARCHITECTURE.md](ARCHITECTURE.md) has a chart of its parts. 

![The Gamma 2 desktop](docs/desktop.png)

It comes in three editions. The two for PCs share one disk image.

| Edition | Starts with | Made for | Image |
|---|---|---|---|
| 32-bit x86 | BIOS | ThinkPad R52 | `dist/gamma2.img` |
| 64-bit x64 | UEFI | ThinkPad X1 Carbon Gen 11 | `dist/gamma2.img` |
| 64-bit ARM | Raspberry Pi firmware | Raspberry Pi 5 and 500 | `dist/gamma2-pi5.img` |

The PC editions have been tested in QEMU and VirtualBox, the ARM edition in QEMU. None has been tried on a real computer yet. See [Raspberry Pi 5 and 500](#raspberry-pi-5-and-500) for what that means there.

| Writer | Browser |
|---|---|
| ![Writer](docs/writer.png) | ![Browser](docs/browser.png) |

## What it has

- A desktop in the style of OS/2 Warp, with 22 drawn wallpapers; your own pictures work too
- A browser with styles, forms, JavaScript and encrypted connections (TLS 1.3)
- A Terminal with a Unix-like shell (`help` lists the commands)
- G+, a small programming language with its own editor, lessons and 25 apps, among them Writer, Sheets, Slides, Chess and Solitaire
- Accounts with passwords and encrypted Documents
- A sound player and system sounds
- Separate programs in their own protected memory, which can send each other messages and run as services

Everything is written for Gamma, encryption included. The fonts and the list of certificate authorities are the exceptions, see [Licences](#licences).

## Build

You need Python 3 with the packages `ziglang`, `Pillow` and `matplotlib` (for one font), and QEMU in `C:\Program Files\qemu` for the commands that run it.

| Command | What it does |
|---|---|
| `python build.py` | builds both editions into `dist/gamma2.img` |
| `python build.py pi` | builds the ARM edition into `dist/gamma2-pi5.img` |
| `python build.py run32`, `run64` or `runarm` | builds, then starts that edition in QEMU |
| `python build.py shot32 N out.png` | takes a picture of demo scene N |
| `python build.py test32 tests/wifi.txt out.png 60` | types the lines of a file into the Terminal, inside QEMU |
| `python tests/run.py` | runs every component test on Windows (about two minutes) |
| `python tests/release.py out.png` | starts `dist/gamma2.img` from USB in both editions and takes a picture |
| `python tests/boards.py pi4 out.png` | starts the ARM edition on QEMU's Raspberry Pi 4 and takes a picture |
| `python tests/boards.py zynq x` | starts it on a board with USB, network and SD parts like the Raspberry Pi 5's, and prints its log |
| `python tools/update_disk.py used.img new.img` | puts new PC kernels on a disk you already use, and keeps its Documents |
| `python tests/run.py disk shell` | runs only the tests you name |

A fresh copy builds without the fonts, because the files made from them are part of the repository. They are made again only when their sources change.

The `javascript` test compares Gamma with Microsoft Edge, so Edge must be installed.

## Apps

Every app is one file in G+. Its second line gives the group and the version: `# App: Office 1.1`. Apps in `gplus` are part of the image. Apps in `gplus/extra` are only offered for download.

`python tools/mkrepo.py` writes all of them into `gamma-apps`, and signs the list. The key is not in the repository, so a copy of this project needs its own: the script makes one and puts its public half into `kernel/appkey.h`. The Apps window reads `index.txt` from this repository over HTTPS. It refuses a list that is not signed with that key, and a file whose size or SHA-256 does not match. To use another address, add a line such as `apps https://example.com/my-apps/` to `settings.txt` in Documents.

**Add icon** in the Apps window puts an app on the desktop. Files can be dragged there from a folder.

## Put it on a USB stick

`dist/gamma2.img` is an image of a whole disk. Write it with Rufus (choose "DD image") or balenaEtcher. **This erases the stick.** Turn off Secure Boot for the 64-bit edition, because Gamma 2 is not signed.

Documents are kept in `GAMMA\DOCS` on the stick.

## Install it on a computer

This works on PCs, not on the Raspberry Pi. One installation contains both editions, so the disk starts on BIOS and on 64-bit UEFI computers.

1. Start the computer from the stick.
2. Open the Γ/2 menu and choose **Install Gamma 2...**
3. Choose the computer's own disk and tick **Erase the whole disk and install Gamma**. **Everything on that disk is deleted, Windows included.** There is no way to keep another system on the same disk.
4. When it says that it is finished, take the stick out and restart.

The disk needs at least 68 MB. Your Documents and accounts are copied from the stick. To update an older Gamma, start from a newer stick and choose **Update Gamma and keep the Documents**. If the computer does not start from the disk, choose the disk in the computer's own start menu.

In the Terminal: `install` lists the disks, `install nvme0 erase` installs.

## Network and devices

**Network** opens from the button beside the CPU meter. It shows the cable and the wireless networks, and connects to the one you choose.

**Devices** lists the parts of the computer and says for each whether it works, needs a file, or has no driver. **Find driver** looks for the file on every disk and USB stick, and then in `gamma-apps/drivers.txt` of this repository. That list is signed like the list of apps, and every download is checked with SHA-512. Drivers for Windows or Linux cannot be used, so today the list has one entry: Intel's file for the 2200BG and 2915ABG Wi-Fi cards.

## Accounts

At the first start Gamma offers to make an account. You can also say **Not now** and make one later in Settings, Accounts. Without an account, anyone who starts the computer sees your files.

- The first account is the administrator. It can add and remove others, up to eight.
- Each person's Documents are encrypted with AES-256. The key comes from the password, so **a lost password means lost files**. Nobody can reset it.
- File names and the system log are not encrypted.
- Gamma locks itself after ten minutes. **Lock** and **Log out** are in the Γ/2 menu.

## Security

A separate program can use only its own memory and its own files. For anything else, Gamma asks you. `programs/security.c` attacks Gamma in every way its author could think of; run it with `sh security.sh`. [AUDIT.md](AUDIT.md) lists what was found and fixed.

Do not trust Gamma with important secrets yet. The Browser runs inside the kernel, no outside expert has checked the code, and Gamma cannot update its own kernel.

## Sound

The Γ/2 menu has **Sounds**, a player for the `.wav` files in Documents. Other formats such as MP3 do not play, and web pages have no sound. Settings, Sound turns off the system sounds. The volume is remembered.

## Raspberry Pi 5 and 500

Write `dist/gamma2-pi5.img` to an SD card or a USB stick in the same way, put it in the Pi and turn it on. **This erases the card.**

No emulator has a Raspberry Pi 5, so this edition was checked in pieces:

| Part | Checked on |
|---|---|
| Kernel, desktop, browser, apps, separate programs | QEMU's ARM computer (`virt`) |
| Screen through the Raspberry Pi firmware | QEMU's Raspberry Pi 4 |
| USB 3 (DWC3), network (Cadence) and SD card drivers | QEMU's ZCU102 board, which has the same kinds of parts |
| Start-up by the Pi's firmware, and the screen | a real Raspberry Pi |
| The link to the Pi 5's USB and network chip | the first version crashed there on a real Pi; the repaired one has only met a simulated chip |
| SD card power, network chip reset, clock | **nowhere yet** |

There is no sound, Wi-Fi or Bluetooth on the Raspberry Pi. If the screen stays black, connect a serial cable to the Pi's debug port (115200 baud); Gamma writes its log there. `tools/mktree.py` writes the short description of the Pi's parts that is on the card. The official `.dtb` files from Raspberry Pi use the same names, so they should work in its place, but that has not been tried.

## Folders

| Folder | Contents |
|---|---|
| `boot` | start-up code for BIOS computers |
| `arch` | the parts that differ between the editions; `arch/arm64` has the ARM start-up, memory, interrupts and Raspberry Pi drivers |
| `kernel` | everything else: drivers, network, desktop, browser, shell |
| `programs` | separate programs that run in their own memory |
| `gplus` | sample programs in G+ |
| `tests`, `tools` | tests, and the scripts that make fonts, icons and certificates |

`kernel/assets.c`, `certs.c` and `gpfiles.c` are generated. Do not edit them by hand.

## Hardware it can use

- **Disks:** IDE, SATA (AHCI, PCs only), NVMe, USB, and SD cards on the Raspberry Pi. FAT16 and FAT32. CDs can be read with `lookdisk` and `fromdisk`.
- **USB:** UHCI, EHCI and xHCI controllers; keyboards, mice, hubs, disks, and CDC-ECM and RNDIS network adapters.
- **Network cards:** Intel PRO/1000, Realtek RTL8139, Broadcom 440x, and the Raspberry Pi 5's own (Cadence).
- **Wi-Fi:** Intel 2200BG and 2915ABG, with open networks or WPA2-AES passwords. Intel's file `ipw2200-bss.fw` is not included; **Install driver** in the Network window gets it over a cable or from a USB stick.
- **Sound:** Intel HD Audio and AC'97.

## Known limits

- The clock shows the computer's own time. If that was never set, Gamma reads the date from a page of cloudflare.com and shows UTC. There is no time zone setting; `date 2026-12-31 18:30` in the Terminal sets another time.
- Graphics are drawn by the processor. There is no 3D and only one screen is used.
- The X1 Carbon's built-in Wi-Fi (Intel AX211) does not work. Use a USB network adapter or a phone that shares its connection over the cable.
- There is no real sleep mode. **Rest** only turns the picture black and idles the processor.
- The fonts cover Latin, Greek and Cyrillic letters. Arabic, Chinese and other scripts show as `?`.
- OHCI USB controllers and CDC-NCM adapters are not supported.
- The Browser has no video, sound, file upload, JavaScript modules or text selection, and it forgets cookies when the computer is turned off.

`AUDIT.md` lists the problems found in the code and what became of them.

## Licences

Gamma 2 is under the [GNU General Public License 3](LICENSE). The letters in `kernel/assets.c` are drawn from Noto Sans and Noto Serif (SIL Open Font License 1.1) and DejaVu Sans and DejaVu Sans Mono (Bitstream Vera licence). `kernel/certs.c` has the public keys of well-known certificate authorities, taken from Mozilla's list (Mozilla Public License 2.0).

The code was written with the help of Claude, an AI by Anthropic.
