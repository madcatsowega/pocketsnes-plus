# PocketSNES+

**PocketSNES+** is a high-performance Super Nintendo / Super Famicom emulator built specifically for the **RS-97 Plus** (`Ingenic JZ4760B`) running **[RetroFW 2.3+](https://github.com/madcatsowega/retrofw-2.3-plus)**.

Based on the RetroFW PocketSNES (Snes9x 1.43) codebase, PocketSNES+ pushes the JZ4760B much further than stock builds by offloading SNES S-DSP audio synthesis to the chip's **330 MHz secondary AUX CPU core**, accelerating audio and video inner loops with **JZ4760B MXU 1.0 SIMD**, optimizing SA-1 / Mode 7 / PPU hot paths, and compiling with **GCC 11.2 + 6-game Profile-Guided Optimization (PGO)**.

> [!IMPORTANT]
> ### Firmware Requirement: RetroFW 2.3+ Required
> **PocketSNES+ requires [RetroFW 2.3+](https://github.com/madcatsowega/retrofw-2.3-plus)** (with **RetroFW Kernel+**).
>
> Standard RetroFW 2.2 / older stock images are **not supported** because PocketSNES+ relies on:
> - **Kernel MXU 1.0 context switching** (prevents MXU register corruption across processes/threads)
> - **`jz_aux.ko` (`/dev/jz_aux`)** to run the 330 MHz JZ4760B AUX coprocessor S-DSP audio engine
> - **RetroFW 2.3+ system libraries** (`libSDL-1.2`, `libpng16`, uClibc toolchain ABI)
>
> *(If `/dev/jz_aux` is temporarily unloaded on RetroFW 2.3+, PocketSNES+ safely falls back to main-CPU S-DSP mixing, though you lose the AUX audio offload speedup.)*

---

## Download & Install

1. Make sure your **RS-97 Plus** is running **[RetroFW 2.3+](https://github.com/madcatsowega/retrofw-2.3-plus)**.
2. Download **`pocketsnes-plus.opk`** from the [**Latest Release**](https://github.com/madcatsowega/pocketsnes-plus/releases/latest).
3. Copy `pocketsnes-plus.opk` onto your device's SD card into:
   ```text
   /media/RETROFW/emu/pocketsnes-plus.opk
   ```
   *(If you have an older PocketSNES+ OPK installed, remove or replace it cleanly while the emulator is not running.)*
4. Launch **PocketSNES+** (or **SNES/SFC+**) from GMenuNX.

---

## What's New in PocketSNES+

### 330 MHz JZ4760B AUX S-DSP Audio Offload
- Runs the SNES **S-DSP voice mixer** — including full 4-point Sony Gaussian interpolation, BRR decoding, and the 8-tap Echo FIR filter — asynchronously on the JZ4760B's second XBurst1 core (`AUX` via `/dev/jz_aux`).
- Keeps audio synthesis data in on-chip `TCSM0`/`SRAM` so the main 65816 / SA-1 / PPU core runs free of audio-mixing CPU overhead and DDR2 bus contention.
- Preserves accurate per-opcode `APU_EXECUTE()` timing so demanding 64 kHz SPC700 music drivers stay crisp without dropped notes.

### JZ4760B MXU 1.0 SIMD & PPU Acceleration
- **MXU 1.0 SIMD assembly** for stereo audio saturation, Echo/FIR mixing, RGB565 subtract color-math (`tile_mxu.S`), and 32-byte burst `memcpy`.
- **Faster rendering pipeline:** zero-LUT SWAR RGB565 color math, occlusion-skip `DrawTile16`, `pref 30` fast framebuffer clears, and Mode 7 / PPU hot-loop optimizations.
- **Fast SA-1 & Co-Processors:** direct BW-RAM fast paths and SA-1 shutdown detection for heavy SA-1 titles (*Kirby Super Star*, *Super Mario RPG*, *Marvelous*), plus support for S-DD1, SuperFX, C4, DSP-1, SPC7110, OBC1, and S-RTC.

### Tuned Binary (GCC 11.2 + 6-Game PGO)
- Compiled with **GCC 11.2.0** (RetroFW 2.3 SDK) and **6-game headless Profile-Guided Optimization** across *Kirby Super Star*, *Top Gear 2*, *Bahamut Lagoon*, *The Legend of Zelda: A Link to the Past*, *Donkey Kong Country 2*, and *Super Mario Kart*.
- Built without `-flto` to keep hot code tightly packed inside the JZ4760B's 16 KB L1 instruction cache.

### Modern Tuning & Quality-of-Life Features
- **Improved Frameskip:**
  - `AUTO` with selectable **Auto-FS mode**: `SMOOTH (1)`, `BALANCED (2)`, or `LEGACY (5)`
  - Fixed `0 (60fps)`, fractional **`1/4 (45fps)`** and **`1/3 (40fps)`**, and manual `1`–`5`
- **Render Resolution Modes:** `FULL 224p`, `HALF-V FAST` (112p line-doubled for tough games), and `INTERLACED` (alternating even/odd scanlines)
- **Scaling Modes:** `ORIGINAL`, `FAST`, `SMOOTH`, `HARDWARE` (IPU), and `CROP`
- **Audio & Timing Controls:** `Prefer fluid` (`Video` / `Both` / `Audio`), selectable sample rate, Stereo, `Sound echo` ON/OFF, `Interpolation` ON/OFF
- **Per-Game Tuning:** In-emulator CPU clock presets (`528`–`678 MHz`), SNES CPU cycles percentage (`75%`–`150%`), per-game and global config saves, and 10 savestate slots with screenshot previews

---

## Controls & Quick Tips

- **Open Emulator Menu:** Press **Start + Select** together (or flick the **Power** switch upward).
- **Save Your Settings:** After changing options, choose **Save global settings** or **Save per-game settings** so your changes persist.
- **Kirby Super Star Tip:** If you notice brief hiccups during level transitions, disable **Save SRAM when changed** and save it as a per-game setting (SRAM is still saved whenever you exit via the menu or switch ROMs).
- **Supported ROM Formats:** `.sfc`, `.smc`, `.swc`, and `.zip`.
- **Save & Config Location:** `~/.snes96_snapshots/` (SRAM, savestates, and `.opt` configs).

---

## Building from Source

PocketSNES+ targets the **RetroFW 2.3 GCC 11.2.0** MIPS32 toolchain and links against `libjzaux.a` from the RetroFW AUX userspace library.

```bash
# Example single-pass build with the RetroFW 2.3 GCC 11.2 SDK:
make clean
make -j$(nproc) \
  CC=/path/to/sdk-2.3/bin/mipsel-RetroFW-linux-uclibc-gcc \
  CXX=/path/to/sdk-2.3/bin/mipsel-RetroFW-linux-uclibc-g++ \
  STRIP=/path/to/sdk-2.3/bin/mipsel-RetroFW-linux-uclibc-strip
```

For maximum performance (matching the official release binary), build with 2-pass PGO (`PGO=generate` → capture `.gcda` profiles on device across representative games → `PGO=use`).

> [!NOTE]
> - **Do not enable `-flto`:** Whole-program inlining overflows the JZ4760B's 16 KB L1 I-cache and regresses real-world FPS.
> - **Always package OPKs with `-comp gzip`:** RetroFW's kernel SquashFS driver expects gzip compression (`mksquashfs ... -comp gzip -all-root -noappend -no-exports -no-xattrs`).

---

## Companion RetroFW 2.3+ Projects

- **[RetroFW 2.3+](https://github.com/madcatsowega/retrofw-2.3-plus)** — Custom firmware image for the RS-97 Plus (required)
- **[RetroFW Kernel+](https://github.com/madcatsowega/retrofw-kernel-plus)** — JZ4760B kernel with MXU 1.0 context switching & AUX coprocessor support
- **[GMenuNX+ Modern](https://github.com/madcatsowega/gmenunx-plus)** — Updated GMenuNX launcher for RetroFW 2.3+
- **[PCSX4All+](https://github.com/madcatsowega/pcsx4all-plus)** — PlayStation 1 emulator with MXU & AUX SPU acceleration

---

## Credits

- **Snes9x Team** — Original Snes9x 1.43 emulation core
- **PocketSNES & RetroFW Contributors** (Scott Ramsby, Nebuleon, pingflood, and the OpenDingux / RetroFW community) — PocketSNES port, menu, and SAL layer
- **Sean Baker (`madcatsowega`)** — RS-97 Plus / JZ4760B AUX S-DSP offload, MXU 1.0 SIMD acceleration, SA-1 / PPU optimizations, and GCC 11.2 PGO release builds

---

## About This Project

This is a personal hobby project built for my own RS-97 Plus using AI-assisted workflows, with all features and builds tested on real hardware. I'm sharing it as-is in case others find it useful, but I'm not accepting pull requests or providing ongoing support / issue triage. Feel free to fork the repository and adapt it however you like!
