# How Gamma 2 is built

```mermaid
flowchart TB
    subgraph ring3["Separate programs (Ring 3, or EL0 on ARM)"]
        samples["Plasma, Primes, services"]
        own["Your C programs"]
    end
    subgraph ring0["Kernel (Ring 0, or EL1 on ARM)"]
        calls["System calls (INT, or SVC on ARM)"]
        subgraph apps["Desktop and apps"]
            login["Log in and lock"]
            desktop["Desktop"]
            player["Sound player"]
            browser["Browser and JavaScript"]
            shell["Terminal (gsh)"]
            gplus["G+ and its apps"]
        end
        subgraph core["Core services"]
            scheduler["Scheduler"]
            memory["Memory and paging"]
            security["Accounts, encryption, permissions"]
            messages["Messages and services"]
            files["Files (FAT16, FAT32, CDs to read)"]
            mixer["Sound mixer"]
            log["Log"]
            net["TCP/IP and TLS"]
        end
        subgraph drivers["Drivers"]
            disk["IDE, SATA, NVMe, SD card"]
            usb["USB 1, 2 and 3"]
            cards["Ethernet and Wi-Fi"]
            sound["HD Audio, AC'97"]
            input["Keyboard and mouse"]
            buses["PCI, ACPI, device tree"]
        end
        subgraph start["Start-up and processor"]
            x86["x86, 32-bit (BIOS)"]
            x64["x64, 64-bit (UEFI)"]
            arm["ARM64, Raspberry Pi 5 and 500"]
        end
    end
    hardware["Hardware"]
    samples --> calls
    own --> calls
    calls --> core
    apps --> core
    core --> drivers
    drivers --> start
    start --> hardware
```

The desktop, the browser, the Terminal and G+ run inside the kernel, on one processor core. Only separate programs run in Ring 3 (EL0 on ARM), each in its own memory. The scheduler switches between those programs.

A separate program has its own page tables. While it runs, they contain only its own memory and one small "door" into the kernel, so it cannot even see where the kernel is. A message between programs, a question for permission and every file access go through that door.

A program can be registered as a service with `service add`. Gamma starts it at log-in and starts it again if it fails, waiting longer each time.

The ARM edition shares everything in `kernel` except the files listed as `PC_ONLY` in `build.py`. Their ARM counterparts are in `arch/arm64`.
