# Gamma 2 code audit

Written on 14 December 2026. Updated on 15 December 2026, after the fixes.

## Where things stand

- **Critical (C1 to C3), high (H1 to H17) and medium (M1 to M28):** all fixed. The text below describes the code as it was before.
- **Low:** comments, unused code, the duplicate sorting and memory search problems are fixed. These are still open:
  - `gsh.c` and `gplus.c` still pack many statements on one line, and some short names such as `pk` and `wr` remain.
  - Register numbers in `disk.c` and `nic.c` are still often bare numbers.
  - The desktop icon says "Console" and its window says "Terminal".
  - Demo scenes are still compiled from `main.c`, but only when `build.py shot32` or `shot64` asks for them.
  - A slow script can hold up the desktop until its time limit ends.
- **Found and fixed on 15 December:** question windows were drawn only in part; letters with accents, Greek and Cyrillic were shown as `?`.

## How it was tested

- `python tests/run.py` passes: memory, encryption, disk (writes and reads that fail at any point, 4,000 damaged disks), web requests, G+, shell, JavaScript against Edge, pictures, browser, damaged pages, Wi-Fi and Ethernet drivers against a simulated card, driver downloads (changed, cut short and unsigned ones), the Raspberry Pi's link to its USB chip, and power tables.
- In QEMU, both editions: start from a disk and from USB, saving, network, HTTPS, sound, Rest, the power button, shutting down, and stopping faulty programs.
- **Not tested:** any real computer. The Intel 2200BG Wi-Fi and Broadcom 440x drivers have only met simulated cards that were written from the same reference as the drivers.

## How it was done

- **Read in full or nearly so:** memory, library, network, TLS, certificates, network cards, disks, FAT, file system, PCI, CPU, input, time, log, window manager, browser, Gamma Shell, both start-up paths, build script.
- **Read in part:** crypto (the hash and AES code was skipped), G+ interpreter, G+ Editor, Notes and folder windows, graphics.
- **Only searched for risky patterns:** Calculator, Paint, Settings, `ui.c`, `splash.c`, `boot/boot32.S`.
- **Not reviewed:** generated files (`assets.c`, `certs.c`, `gpfiles.c`).
- The JavaScript engine is new and was tested separately, so it has its own section at the end.

Each finding is marked:

- **Confirmed**: reproduced with a small test on Windows.
- **By reading**: clear from the code, but not reproduced.

At the time of the audit, nothing had been run in QEMU or on a real computer.

---

## Critical

### C1. Any HTTPS site can be impersonated (confirmed)
`kernel/tls.c`, the handshake loop in `tls_connect`

The server must prove that it owns its certificate (the CertificateVerify message). The code checks that message if it arrives, but never requires it. A test server that had only a copy of example.com's public certificates, and no private key, was **accepted as example.com**.

Fix: make each handshake message mandatory and accept them only in the right order.

### C2. A web server can overwrite kernel memory (confirmed)
`kernel/net.c`, chunked decoding in `http_get`

A chunk size of `7fffffff` overflows `o + size`, so the length check passes. In the test, a 17-byte answer led to a request to copy 2,147,483,647 bytes.

Fix: compare with `size > bl - o`, and stop reading digits when the size is too large.

### C3. A damaged or hostile disk can overwrite kernel memory at start-up (confirmed arithmetic)
`kernel/fat.c`, `file_read`

`sz + cs` is a 32-bit sum. A file marked as 4 GB gets a 4,095-byte buffer, and whole clusters are then read into it. Documents are loaded at start-up, so this happens before you can do anything.

Fix: use a 64-bit sum and refuse files above a set size.

---

## High

### Security and crashes from the network

**H1. A second Certificate message leaves pointers to freed memory (by reading).** `tls.c` frees the old message while `certs[0]` still points into it.

**H2. Unencrypted records are accepted after encryption starts (by reading).** `tls.c`, `read_record`. Someone on the network can fake a "connection closed" and cut a page short without any warning.

**H3. A server can freeze the computer with a huge RSA exponent (by reading).** `crypto.c` `mont_pow` has no limit on the exponent length, and certificates are checked before they are trusted.

**H4. A server can stop the kernel by sending too much (by reading).** `net.c` `tcp_rx` ignores its own receive window and keeps enlarging the buffer. `tls.c` `next_hs` accepts messages up to 16 MB. When memory runs out, `kmalloc` stops the whole system.

**H5. Closing the Browser while a page loads uses freed memory (by reading).** `browser.c` `br_show`. The desktop keeps running during a download, so the window can be closed and freed, and then `br_show` writes to it. The old page text is also freed before the new page arrives, while the window can still be laid out again.

**H6. Text can be read past its end (by reading).** `lib.c` `utf8_next` skips 4 bytes after checking only one of them. Broken text on a web page can step over the end marker.

### Data loss

**H7. Saving to a full disk destroys the old version (by reading).** `fat.c` `file_write` deletes the old contents first. If the new contents do not fit, or the power fails, both are gone.
Fix: write the new clusters, switch the directory entry, then free the old ones.

**H8. A read error can replace your edited files with the starter files (by reading).** `fat.c` `storage_init` treats "could not read" the same as "empty folder" and then writes `readme.txt` and `mypage.html` again.

**H9. Start-up writes to every FAT32 partition, including Windows' own (by reading).** `fat.c` `fat_mount` marks the free-space count as unknown on every partition it finds, even ones Gamma never uses.

**H10. A damaged FAT can send writes outside the partition (by reading).** `fat.c` `wr` is limited only by the whole disk, and cluster numbers are not checked against the partition size.

**H11. `usedisk` overwrites files without asking and hides failures (by reading).** `fat.c` `storage_use` replaces files with the same names and ignores write errors, then says the move worked.

**H12. Shell output can go to the wrong file (by reading).** `gsh.c` `exec_simple` keeps the file name in one shared `static` buffer. With `f() { echo x > b; }; f > a`, the output of `f` goes to `b`, and `a` is never written.

### Crashes from normal use

**H13. An apostrophe in an alias crashes the kernel (confirmed up to the bad copy length).** `gsh.c`, alias expansion in `p_command`. After `alias x="don't"`, typing `x` copies -1 items.

**H14. Deep nesting overflows the kernel stack (confirmed with a 128 KB stack).** `gplus.c`. A G+ expression with 500 nested brackets crashed, and so did showing a list that contains itself.

**H15. Closing a window at the wrong moment uses freed memory (by reading).** `wm.c`. An open menu keeps a pointer or index to a window that may have closed. A drag keeps `drag_win`, and a pressed title button can be left with a NULL window.

### Hardware

**H16. The RTL8139 driver reads damaged packets when its buffer wraps (by reading).** `nic.c` `rtl_recv`. The card is told to continue past the end of the buffer, but the code reads from the beginning. H17 then lets the bad data through.

**H17. Received checksums are never checked (by reading).** `net.c` `ip_rx`, `tcp_rx`, `udp_rx`. Damaged data is accepted as good.

---

## Medium

### Network and encryption
- **M1.** `net.c` `find_hdr` searches the page body as well as the headers. A page that contains the line `Transfer-Encoding: chunked` is decoded wrongly.
- **M2.** Incomplete downloads are reported as complete (over 8 MB, after a timeout, or when the connection drops). `wget` then saves a cut-off file.
- **M3.** A redirect from `https://` to `http://` is followed silently. Relative redirects fail, and a port number is lost.
- **M4.** DNS answers are accepted from any address, with a fixed local port and a guessable number.
- **M5.** If the clock is before 2024, certificate dates are not checked and you are not told (`net.c` `date_now`).
- **M6.** `x509.c` does not check certificate purpose, path length, name limits or unknown critical extensions.
- **M7.** `crypto.c` random numbers come only from timing and the clock. The X1 has a hardware random source (RDRAND) that is not used.
- **M8.** `tls.c` reads a few bytes past short ServerHello and Certificate messages, and does not reject an all-zero shared key.
- **M9.** `nic.c` `e_send` sends leftover bytes of an earlier packet in short frames.
- **M10.** A web page can contain `run:` links. One click starts a G+ program on your computer (`browser.c` `br_mouse`).

### Files and disks
- **M11.** Documents with names of 64 characters or more, or beyond the 128-file limit, are skipped without a message.
- **M12.** One very large file in `GAMMA\DOCS` stops start-up with "Out of memory".
- **M13.** Non-English letters in file names become `_`, so two files can be mixed up as one.
- **M14.** Deleting a file ignores disk errors. The file says "Shredded" and comes back after a restart.
- **M15.** After one SATA error the port is not reset, so later reads fail too. `ahci_write` ignores a failed flush.
- **M16.** `fat.c` `dir_grow` loops forever on a circular cluster chain, and `fat_set` errors are ignored.
- **M17.** Notes throws away unsaved text without asking, both on close and with **New**.

### Shell
- **M18.** `$(( (0-9223372036854775807-1) / (0-1) ))` stopped the test program. In the 64-bit edition this would stop the kernel.
- **M19.** `unset USER` followed by `whoami` reads from address 0.
- **M20.** `2>` and `&` are accepted but do nothing. By your rules these are fake features.
- **M21.** A running command cannot be interrupted. Ctrl+C is ignored while one is busy.

### Wrong messages on screen
- **M22.** The shut-down window says that saved work will be lost. This is false when Documents are on a disk (`wm.c` `sd_paint`).
- **M23.** `df` always says "in memory" for Documents.
- **M24.** The Documents readme says that files are saved on the disk, even when no disk is in use.

### Browser
- **M25.** A `<` inside a script can swallow the closing `</script>` and leave the rest of the page blank.

### Build
- **M26.** Taking a screenshot (`build.py shot32`) overwrites `dist/gamma2.img` with the demo build.
- **M27.** Unused-code warnings are turned off in `build.py`, which hid the leftovers listed below.
- **M28.** There is no README, and no single command that runs all tests.

---

## Low: structure, style and leftovers

**Coupling**
- `net.c` (767 lines) holds Ethernet, ARP, IP, UDP, DHCP, DNS, TCP and HTTP. It also runs the desktop loop while waiting.
- `fs.c` shows desktop messages itself.
- Several functions are declared by hand inside `.c` files instead of in a header (`gsh.c`, `files.c`, `main.c`, `fs.c`).
- Demo scenes are compiled from `main.c`, the production start-up file.

**The same thing written several times**
- Growing text buffer: `gsh.c`, `gplus.c`, `js.c`.
- Day-of-week calculation: `wm.c`, `gsh.c`.
- Output redirection: twice in `gsh.c`.
- Wrapped text lines: `gsh.c` and `gpstudio.c`.

**Leftover code that does nothing**
- `gsh.c`: `flush_top`, `sb_printf`, `is_num`, an empty `if` in `run_line`, `sh->cwd[0] ? "/" : "/"`
- `gplus.c`: `g_strdup`
- `browser.c`: `close ? 8 : 8`
- `wm.c`: `g` in `edges_at`, `D_SCROLLWIN`, `M_MOVE_TOP`
- `fat.c`: `fresh`
- `net.c`: the first `fin_sent` line in `tcp_timers`
- `mem.c`: the in-use marker is written but never checked

**Naming**
- Files say both "Gamma OS" and "Gamma 2". The desktop says "Console", the window code says "Terminal". Comments say "G+ Studio" and "G+ Editor".
- Short names such as `rd`, `wr`, `pk`, `sk`, `gn` and `br_t` break your rule on descriptive names.
- Register numbers in `disk.c` and `nic.c` are often bare numbers.

**What makes the code look generated**
- Long `=====` banner comments in most files, and comments that explain the line below them.
- Many statements packed on one line, mostly in `gsh.c` and `gplus.c`.
- Most files written before today still have comments. The JavaScript engine no longer has any.

I suggest fixing these because they make the code clearer, not to hide how it was written.

**Speed**
- `kmalloc` searches a list from the start every time.
- `sort` in the shell is very slow on long files.
- Out-of-order network packets are dropped and sent again.

---

## JavaScript engine

These limits are known:

- A script may run for 15 seconds before it is stopped. The desktop does not respond during that time. After that, the page's timers are dropped and its later scripts get half a second each.
- Typed arrays such as `Int32Array` are missing, so some pages start only partly.
- Memory is limited to 64 MB per script. 200,000 small objects do not fit.
- Dates are UTC only.
- `WeakMap` and `WeakSet` keep their contents alive.
- The `js` command shows its normal output only when the script ends. A script with an endless `setInterval` runs until you close the window.

---

## Problems found after the first VirtualBox test

- **Crash on duckduckgo.com.** Every timer started the next one from inside itself, until the kernel ran out of stack. Fixed. The `timers` test runs 40,000 timers in a row.
- **A page could freeze the desktop for good.** A script could catch the error that should have stopped it, and then run without a limit. Fixed. The `stubborn` test covers it.
- **Keys were lost** while a G+ app was busy. They now wait in a queue of 32.
- **Google.** Its home page works. Its result pages refuse browsers that they do not know, so searches go to DuckDuckGo's plain HTML pages.

## Problems found while adding ARM

- **A computer with an unset clock could not open secure pages**, because certificates cannot be checked without a date. Gamma first asked a time server. Since the security update it reads the date from an HTTPS page instead, which cannot be changed on the way without the server's key. One weakness stays: until the clock is set, the dates in that server's certificate cannot be checked.
- **SATA disks are not found on ARM.** The driver expects PC firmware to wake the drive. No Raspberry Pi has SATA, so this is left as it is.

## Security update

An attack program (`programs/security.c`), hostile web pages and damaged files were used against all three editions. These problems were found and fixed:

| Problem | Now |
|---|---|
| A program could read every file, Wi-Fi keys included | It reaches its own files; for others Gamma asks you |
| A program could use up the memory and stop the kernel | A part of the memory is kept for the kernel |
| A program's page tables contained the whole kernel | They contain one small door page |
| A program could run its own data | Data cannot run, also on 32-bit processors without that feature |
| Programs always had the same addresses | Random at each start |
| Damage of the kernel's stack was not noticed | Guards stop Gamma with a message |
| G+ programs and local web pages could read private files | Refused |
| G+ programs could double a text or list until the kernel stopped | Limits, with a message |
| A web page with endless elements stopped the kernel, others froze it | Limits for memory, layout and script time |
| Cookies went to other sites' requests | SameSite rules, Lax by default |
| The app list was not signed | Signed, and checked before use |
| The clock came from an unsigned answer | From an HTTPS page |
| Anyone who turned the computer on saw the files | Accounts, with encrypted Documents |

What is left: the Browser, its JavaScript and G+ run inside the kernel, so an error in them can reach everything. Gamma is not signed for Secure Boot and cannot update its own kernel. It does not ask whether a certificate was withdrawn. Nobody outside this project has tested it.
