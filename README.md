# MPC NES — NES emulator for Akai MPC One (QuickNES core)

**English** | [简体中文](#简体中文)

A real NES emulator for Akai MPC One, built for the MPC OS **Launcher** using the
[QuickNES](https://github.com/libretro/QuickNES_Core) core and the platform lessons learned
from the [MPC DOOM port](https://github.com/iXeor/DOOM_MPC). No firmware modification or root
access is needed: the Launcher stops `acvs`, runs NES on DRM/KMS with ACVA3 audio and the
controller's raw MIDI, then restarts `acvs` on exit.

**Verified on a physical MPC One Gen 2** (hardware `ACVA3`, aarch64, MPC OS 3.11.0.12,
kernel 6.18.65-imb-2026-11-23-rt9): custom 1280×800 ROM browser, QuickNES game rendering scaled
3× on the 800×1280 DSI panel, ACVA3 44.1 kHz audio, G2 pad/button input and functional-zone
pad backlights. The bundled MIT-licensed example ROM runs at 60.24 fps with 0 audio underruns
and 0 dropped audio frames over an 1800-frame automated test. An ARM32 Gen 1 build is included.

**Release artifact:** [`dist/MPC-NES-MPC-One.zip`](dist/MPC-NES-MPC-One.zip)
(contains ARM64 + ARM32 binaries, Launcher, licenses and the bundled demo ROM).

## English

### Install

1. **Save your MPC project first.** The Launcher stops `acvs`; unsaved changes are lost.
2. Extract the ZIP to the root of a USB/SD drive so that
   `Launchers/NES/launcher.json`, `Launchers/NES/launch.sh`, `bin/`, `data/` and `roms/` exist.
3. On the MPC One open **Preferences → Enhancements (Beta) → Enable Enhancements** and
   enable **Launchers**. Accept the Beta notice.
4. Open the mode menu, go past the last page of mode tiles and press the **NES** tile.
5. The built-in ROM browser lists every `.nes` file in the package's `roms/` folder. Use
   **D-PAD up/down** (pad 10 / pad 6) or the **DATA JOG WHEEL** to select and **A** (pad 4),
   **START** (pad 2), or **pushing the data wheel** to play.
6. To quit, **hold STOP or MENU for about 1.2 seconds**. The Launcher restarts `acvs`
   automatically. Short STOP is NES Select; short MENU is NES Start.

Put your own (legally obtained) `.nes` files in `Launchers/NES/roms/` before launching. Two
MIT-licensed homebrew demos are included: `nes-starter-kit.nes` (*NES Starter Kit* / Quirk's
Adventure) and `falling.nes` (*Falling* by tragicmuffin), so the ROM browser immediately has
two entries to scroll through. No commercial ROMs are included. If the drive is read-only,
ROMs still work and battery saves last for the current run only.

### Default controls

| NES | MPC control |
|---|---|
| D-PAD left / right | pad 5 / pad 7 |
| D-PAD up / down | pad 10 / pad 6 |
| A | pad 4 or pad 8 |
| B | pad 3 or pad 9 |
| START | pad 2 or pad 11; short MENU; PLAY / MAIN / jog click; data wheel push |
| SELECT | pad 1 or pad 12; short STOP |
| RESET (hard reset) | pad 13 or pad 16 |
| ROM browser: save + return to list | pad 15 |
| — | pad 14 (unmapped) |

Edit `Launchers/NES/data/controls.cfg` (`padN = token`; tokens: `up down left right a b select
start reset menu none`). The ROM browser also accepts the DATA JOG WHEEL (G2 Private-port CC 100,
signed relative steps; legacy CC 96 is also accepted) for list selection, and its push
(Note 32) as START/play. The other pad buttons
work in-game. In-game **pad 15** saves SRAM and returns to the ROM list without quitting the
Launcher; long-holding STOP/MENU still exits all the way to MPC.

Pad backlight colours follow the **function** assigned to each pad:

| Functional zone | Default pads | Colour |
|---|---|---|
| D-PAD movement | 5, 6, 7, 10 | green |
| A / B action buttons | 3, 4, 8, 9 | red |
| START / SELECT / ROM menu | 1, 2, 11, 12, 15 | purple |
| RESET | 13, 16 | amber |
| Unmapped / other | 14 | dim grey |

The pressed pad turns white and returns to its zone colour on release; unpressed pads are
refreshed every 5 seconds. Remapping a pad moves its colour with the new function.
`MPC_NES_NO_LEDS=1` disables LED control; `MPC_NES_LED_MODEL=0xNN` overrides the Akai SysEx
model byte (`0x00` is reported by the G2 identity reply; the ARM32 MPC One Gen 1 build defaults
to its product ID `0x46`).

### Features

- **QuickNES 0.7.0 core** vendored as plain C sources (`vendor/quicknes/nes_emu`), compiled into
  a single static executable (no libretro wrapper/SDL/Qt dependency). iNES/NES 2.0 loading and
  the core's supported mappers; typical mapper 0/1/2/3/4/7 and MMC3 games work.
- **ROM browser** on the same pixel framebuffer used by the emulator: dynamically growing list
  with no fixed entry limit, scrolling, selected-row highlight, and an error message when a ROM
  is unsupported. ASCII filenames use the 8×8 bitmap font; UTF-8 names are decoded and rendered
  in 16×16 cells from embedded **GNU Unifont 18.0.02 BMP** glyphs (Chinese, Japanese, Korean,
  Cyrillic, accented Latin, etc.). No external UI toolkit or system font is needed.
- **Video**: DRM/KMS dumb buffers, portrait 800×1280 DSI output rotated 90° into an upright
  1280×800 XRGB8888 canvas. NES frames (256×240) use integer 3× scaling, centred at 768×720.
  Double-buffered **asynchronous** KMS page flips; the display refreshes at its own rate
  (measured 60.1 Hz) without blocking emulator frames.
- **Audio**: direct ALSA raw ioctl backend on the ACVA3 codec (auto-detected from
  `/proc/asound/cards`; Gen 2 can enumerate it as card 0 or card 1 after reboot). 44.1 kHz,
  2 channels, S32_LE, **period 256, buffer 1024**; stereo 16-bit frames from QuickNES are
  queued in a 16384-frame ring with a 2940-frame prefill. The emulator is paced by the audio
  queue, not by vblank. In the 1800-frame G2 test: 1,320,982 frames queued, **0 underrun
  blocks, 0 dropped audio frames**.
- **Input**: raw MIDI on the controller's Public/Private subdevices, auto-selecting the
  `MPC One+ Pro` node (card index can change after boot: `/dev/snd/midiC1D0` on this boot).
  Per-pad/button edge debouncing tolerates G2 repeated pressure Note On frames and mirror-port
  deliveries, exactly as fixed in the DOOM port. Battery SRAM is loaded/saved as
  `saves/<rom>.sav` when writable.
- **Launcher**: `launch.sh` copies only the ELF to `/tmp`, chmods it, stops `acvs`, runs NES
  with `HOME`/ROM/save/control directories set, and restores `acvs` on EXIT and on
  HUP/INT/TERM. ROMs are read directly from the drive (so a 1377-ROM library does not exhaust
  RAM). No system files or firmware are modified. MPC_NES_MAX_FRAMES and
  MPC_NES_AUTOLOAD are test-only environment knobs.

### Build from source

Requires Python 3.9+ and Zig (the build script looks for `$ZIG`, `zig` on PATH, or the Zig
inside the sibling `mpc-plugin-builder-sdk`).

```sh
python test.py                  # host tests: NES pad defaults/remap and MIDI parser
python build.py                 # default: ARM32 + ARM64, Launcher and ZIP
python validate_package.py      # ELF/Launcher/demo ROM/ZIP validation
```

Outputs: `build/bin/mpc-nes-arm32`, `build/bin/mpc-nes-arm64`,
`dist/Launchers/NES/`, `dist/MPC-NES-MPC-One.zip`, `build-info.json`.
The final ARM64 binary is 3,039,920 bytes; its SHA-256 is recorded in `build-info.json`.
`build.py` compiles the frontend with warnings enabled and the vendored QuickNES files with
warnings suppressed; both targets are static musl ELF (`armv7hf` EABI5 and `aarch64`).

### Repository layout

- `src/main.c` — ROM browser, emulator loop, SRAM save/load, audio-queue pacing.
- `src/mpc_video.c` — DRM/KMS, double buffering, asynchronous page flips, rotation.
- `src/nes_render.c` — QuickNES indexed-frame to XRGB8888 integer scaling.
- `src/mpc_audio.c` — ALSA PCM device setup and audio thread/ring.
- `src/mpc_input.c`, `src/mpc_controls.c`, `src/mpc_midi.c` — raw MIDI pads/buttons, remapping
  and LED functional zones.
- `src/mpc_ui.c`, `src/font8x8_basic.h` — ASCII bitmap font, UTF-8 decoder, Unifont glyph
  renderer, filename truncation and drawing helpers.
- `vendor/quicknes/` — vendored QuickNES `nes_emu` C sources, RetroArch MIT endian headers,
  GPL license and provenance note (`SOURCE.txt`).
- `vendor/unifont/` — GNU Unifont 18.0.02 BMP bitmap data (`unifont_bmp.bin`, 65,536 code points),
  license, provenance note and the generator script in `tools/make_unifont_bmp.py`.
- `launcher/` — `launch.sh`, `launcher.json`, 70×70 NES controller tile, quick README,
  default `controls.cfg`, MIT demo ROM + license.
- `docs/` — real G2 menu/game screenshots and verification log excerpt.
- `dist/` — staged `Launchers/NES` and final release ZIP.
- `LICENSE` — top-level GPL-2.0 license text for this distribution; the component notices in
  `vendor/quicknes/`, `launcher/MPC-PORT-LICENSE.txt` and `launcher/roms/` apply as described above.

### Validation

- `test.py` passes: defaults/override parsing and MIDI running-status/pressure parsing.
- `validate_package.py` passes: scripts, 70×70 PNG, ARM32/ARM64 ELF class/machine/static check,
  build-info hashes, iNES demo magic and SHA-256, ZIP CRCs and ZIP/staged equality.
- **ROM-browser regression on Gen 2** (v1.0.1): against a real library of **1374 `.nes` files**
  (previous limit was 64), the menu log reports `1374 .nes file(s)` and the UI shows
  `1 / 1374`. A screenshot captured from DRM shows Chinese title names with proper glyphs
  (e.g. `1942-v1[高伟].nes`, `1943 中途岛海战(大字体)[高伟].nes`); mixed ASCII/CJK and
  names longer than the row width truncate on UTF-8 code-point boundaries.
  Screenshot: [`docs/screenshot-nes-unicode-1374.png`](docs/screenshot-nes-unicode-1374.png).
- **QEMU ARM32 (Debian 6.1.0-50-armmp, Cortex-A15, virtio-gpu)**: the ARM32 binary loads
  `falling.nes`, opens a 1280×800 @75 Hz DRM output with double-buffered page flips, runs 120
  frames with `core error_count=0` and exits 0 (`MPC_NES_VM_EXIT=0`). Input/audio are disabled
  in this VM (no controller/ALSA device); this validates the 32-bit CPU/video/core path, while
  the Gen 2 checks below validate audio/input/LEDs on real hardware. Log:
  [`docs/verification-qemu-arm32.log`](docs/verification-qemu-arm32.log).
- **Real MPC One Gen 2**:
  - `/dev/dri/card0`: `800x1280 @ 60.1 Hz scanout, stride 3200, double-buffered page flip,
    rotation 90 -> 1280x800 upright`.
  - `/dev/snd/pcmC0D0p` after the current boot: `44100 Hz, 2 ch, S32_LE, period 256, buffer
    1024`; ring prefill 2940 frames (~66 ms).
  - `/dev/snd/midiC1D0`: `id='USB MIDI' name='MPC One+ Pro' sub='MPC Studio Live Public'
    subdevices=2/3`; `functional pad backlights enabled (model 0x00)`; `controller ready`.
  - `nes-starter-kit.nes`: 262,160 bytes, iNES magic, loaded successfully; `mapper=18` is the
    core's raw flags value (iNES mapper 1 / MMC1, 256 KiB PRG + 128 KiB CHR).
  - 900-frame and 1800-frame automated runs: status 0, **core error_count=0**, clean return to
    `acvs=active`; 1800-frame perf: **60.24 fps**, total 16,601 µs/frame (emu 57 µs, audio 3 µs,
    render 520 µs, present 2,770 µs; remaining time is pacing sleep); audio **0 underruns,
    0 drops**, 1,320,982 queued frames.
  - DRM-captured screenshots: [menu](docs/screenshot-nes-menu.png),
    [bundled game title](docs/screenshot-nes-game.png).
  - Log excerpts: [docs/verification-mpc-one-g2.log](docs/verification-mpc-one-g2.log).
- Earlier synchronous-page-flip build on G2 measured 57.53 fps and 531 underrun blocks (audio
  choppy); the async + audio-queue design above is the fix and is what is now shipped.

### Known limitations

- Verified on MPC One Gen 2 (ACVA3) only. ARM32 Gen 1 is built and packaged but the latest
  audio/input changes have not been tested on physical Gen 1. Other MPC/Force models untested.
- Game compatibility is QuickNES's mapper set; exotic mappers/peripherals (light gun, Famicom
  disk, VS system, expansion audio beyond the core defaults) are not guaranteed. Unsupported
  ROMs show the core's error text in the browser.
- No save-state UI, cheats, rewind, netplay, multiple controllers, or audio/video options.
  Battery SRAM auto-save is implemented (`.sav`); save states are not.
- In-game **pad 15** returns to the browser (saving battery SRAM first). There is no on-screen
  “exit to menu” prompt; if you remap pad 15, the `menu` token is the action to assign.
- Audio has ~90 ms total pipeline latency (ring prefill 66 ms + ALSA buffer 23 ms) chosen for
  glitch-free playback on this device; video may drop some frames because the DSI panel is
  60.1 Hz while the NES NTSC frame rate is 60.0988 Hz.
- The ROM browser handles UTF-8 BMP code points (Unifont); characters outside the BMP (most
  emoji) and invalid UTF-8 byte sequences are shown as `?`.
- Third-party Launcher runs with MPC application privileges; back up your projects/drive.

### Credits and licenses

- **QuickNES 0.7.0** © Shay Green / blargg and contributors; individual `nes_emu` files are
  LGPL-2.1-or-later, repository `LICENSE` is GPL-2.0; vendor provenance in
  [`vendor/quicknes/SOURCE.txt`](vendor/quicknes/SOURCE.txt).
- `retro_endianness.h` / `retro_inline.h` © The RetroArch team, MIT.
- **NES Starter Kit** example ROM and license © igwgames, MIT; see
  [`launcher/roms/NES-STARTER-KIT-LICENSE.txt`](launcher/roms/NES-STARTER-KIT-LICENSE.txt).
- **GNU Unifont 18.0.02** BMP glyph data: SIL Open Font License 1.1 and GPL-2.0-or-later with the
  GNU font embedding exception; see [`vendor/unifont/LICENSE.txt`](vendor/unifont/LICENSE.txt).
- `font8x8_basic.h` by Daniel Hepper (public domain), based on Marcel Sondaar/IBM VGA fonts.
- MPC platform/frontend code and Launcher scripts: GPL-2.0-or-later; see
  [`launcher/MPC-PORT-LICENSE.txt`](launcher/MPC-PORT-LICENSE.txt). Platform approach and input
  lessons reuse the [MPC DOOM port](https://github.com/iXeor/DOOM_MPC).
- Controller/LED SysEx details from public community work: TheKikGen/MPC-LiveXplore,
  nzimas/granola-openmpc, mpc-addin-remote. No Akai firmware or proprietary code is included.

---

## 简体中文

把 NES 模拟器移植到 Akai MPC One 的 MPC OS **Launcher**：基于
[QuickNES](https://github.com/libretro/QuickNES_Core) 核心，并复用
[MPC DOOM 移植](https://github.com/iXeor/DOOM_MPC) 的 DRM/KMS、ACVA3 音频和 raw MIDI 经验。
不需要改固件或 root：启动器停止 `acvs`，让 NES 接管屏幕/音频/控制器，退出时自动恢复 `acvs`。

**已在真机 MPC One Gen 2 验证**（硬件 `ACVA3`，aarch64，MPC OS 3.11.0.12，内核
6.18.65-imb-2026-11-23-rt9）：自绘 1280×800 ROM 浏览器；QuickNES 画面在 800×1280 DSI 面板上
旋转 90° 并 3× 整数缩放；ACVA3 44.1 kHz 音频；G2 pad/按钮输入与按功能区点亮的 pad 背光。
自带 MIT 许可示例 ROM 在 1800 帧自动测试中达到 **60.24 fps**，音频 0 欠载、0 丢帧。
包内同时包含 ARM32（Gen 1）构建。

**发布包：** [`dist/MPC-NES-MPC-One.zip`](dist/MPC-NES-MPC-One.zip)
（含 ARM64 + ARM32 可执行文件、Launcher、许可证和自带示例 ROM）。

### 安装

1. **先保存 MPC 当前工程。** 启动器会停止 `acvs`，未保存的改动不会保留。
2. 把 ZIP 解压到 U 盘/SD 卡根目录，使 `Launchers/NES/launcher.json`、
   `Launchers/NES/launch.sh`、`bin/`、`data/`、`roms/` 存在。
3. 在 MPC One 打开 **Preferences → Enhancements (Beta) → Enable Enhancements**，
   启用 **Launchers** 并接受 Beta 提示。
4. 打开模式菜单，翻到模式磁贴最后一页，点击 **NES** 磁贴。
5. ROM 浏览器会列出 `roms/` 里的每个 `.nes` 文件。用 **D-PAD 上/下**（pad 10 / pad 6）
   或 **DATA JOG WHEEL 滚轮**选择，按 **A**（pad 4）、**START**（pad 2）或**按下滚轮**开始游戏。
6. 退出：**按住 STOP 或 MENU 约 1.2 秒**，启动器自动重启 `acvs`。STOP 短按是 NES Select，
   MENU 短按是 NES Start。

把自己的（合法取得的）`.nes` 文件放进 `Launchers/NES/roms/` 后再启动。自带两个 MIT 许可的
自制示例：`nes-starter-kit.nes`（*NES Starter Kit*，Quirk's Adventure）与 `falling.nes`
（tragicmuffin 的 *Falling*），所以 ROM 浏览器一启动就有两个条目可滚动选择；不包含商业 ROM。
驱动只读时仍可玩，电池存档只在本次运行有效。

### 默认控制

| NES 功能 | MPC 控制 |
|---|---|
| D-PAD 左 / 右 | pad 5 / pad 7 |
| D-PAD 上 / 下 | pad 10 / pad 6 |
| A | pad 4 或 pad 8 |
| B | pad 3 或 pad 9 |
| START | pad 2 或 pad 11；MENU 短按；PLAY / MAIN / 飞轮按下；滚轮按下 |
| SELECT | pad 1 或 pad 12；STOP 短按 |
| RESET（硬复位） | pad 13 或 pad 16 |
| 返回 ROM 列表（先保存 SRAM） | pad 15 |
| — | pad 14（未映射） |

编辑 `Launchers/NES/data/controls.cfg`（`padN = token`；token 为
`up down left right a b select start reset menu none`）。ROM 浏览器还支持用 **DATA JOG WHEEL
滚轮**（G2 Private 端口 CC 100，兼容旧 CC 96；7-bit 有符号相对增量）选择，滚轮按下（Note 32）等同
START/确认；其余 pad 按钮在游戏内生效。游戏内按 **pad 15** 会保存 SRAM 并回到 ROM 列表
（不退出 Launcher）；长按机身 STOP/MENU 仍然退出到 MPC。

Pad 背光按**映射后的功能**分组：

| 功能区 | 默认 pad | 颜色 |
|---|---|---|
| D-PAD 移动 | 5、6、7、10 | 绿色 |
| A / B 动作键 | 3、4、8、9 | 红色 |
| START / SELECT / ROM 菜单 | 1、2、11、12、15 | 紫色 |
| RESET | 13、16 | 琥珀色 |
| 未映射/其他 | 14 | 暗灰 |

按下时变白，松开恢复功能区颜色；未按下的 pad 每 5 秒刷新一次。改键后颜色自动跟随新功能。
`MPC_NES_NO_LEDS=1` 关闭背光控制；`MPC_NES_LED_MODEL=0xNN` 覆盖 Akai SysEx 型号字节
（G2 的 Identity Reply 型号字节为 `0x00`；ARM32 MPC One Gen 1 构建默认使用其产品 ID `0x46`）。

### 功能要点

- **QuickNES 0.7.0 核心**以纯 C 源码内嵌（`vendor/quicknes/nes_emu`），直接链接成静态可执行
  文件，不依赖 libretro 包装、SDL 或 Qt；支持 iNES/NES 2.0 和 QuickNES 的 mapper 集合
  （常见 mapper 0/1/2/3/4/7、MMC3 游戏可运行）。
- **自绘 ROM 浏览器**：与模拟器共用像素帧缓冲；ROM 列表动态增长，**没有 64 项之类的固定上限**，
  支持滚动、选中高亮和 ROM 加载失败时的核心错误信息。ASCII 文件名用 8×8 位图字体；UTF-8
  文件名会解码，并用内嵌 **GNU Unifont 18.0.02 BMP** 字形以 16×16 单元渲染（中文、日文、
  韩文、西里尔文、带重音的拉丁字母等）。不依赖外部 GUI 库或系统字体。
- **显示**：DRM/KMS dumb buffer；800×1280 竖向 DSI 输出旋转 90° 到 1280×800 XRGB8888 画布。
  NES 256×240 画面采用 3× 整数缩放，居中 768×720。双缓冲**异步** KMS page flip；面板
  按自己的刷新率（实测 60.1 Hz）显示，不阻塞模拟器帧。
- **音频**：直接 ALSA raw ioctl 访问 ACVA3 编解码器（从 `/proc/asound/cards` 自动识别；
  Gen 2 重启后卡号可能在 0/1 之间变化）。44.1 kHz、2 声道、S32_LE、**period 256、
  buffer 1024**；QuickNES 的立体声 S16 帧进入 16384 帧环形缓冲，预填充 2940 帧（约 66 ms）。
  模拟器由音频队列节拍驱动，不再被 vblank 阻塞。1800 帧真机测试：队列写入 1,320,982 帧，
  **0 欠载、0 丢弃**。
- **输入**：Public/Private raw MIDI 子设备自动选择 `MPC One+ Pro`（本次启动为
  `/dev/snd/midiC1D0`）。按每个 pad/按钮的物理边沿去重，兼容 G2 按住时的重复压力 Note On
  和双端口镜像事件——与 DOOM 移植修复的经验一致。可写 `saves/` 时自动读写电池 SRAM
  `saves/<rom>.sav`。
- **Launcher**：`launch.sh` 只把 ELF 复制到 `/tmp`、chmod、停止 `acvs`，设置
  `HOME`/ROM/存档/控制目录后启动 NES；EXIT 和 HUP/INT/TERM 时恢复 `acvs`。ROM 直接从
  驱动读取（1377 个 ROM 的列表不会占满 RAM）。不修改系统文件或固件。
  `MPC_NES_MAX_FRAMES`、`MPC_NES_AUTOLOAD` 仅用于测试。

### 从源码构建

需要 Python 3.9+ 与 Zig（依次查找 `$ZIG`、PATH 中的 `zig`、同级 `mpc-plugin-builder-sdk` 自带 Zig）。

```sh
python test.py                  # 主机测试：NES pad 默认/覆盖映射与 MIDI 解析器
python build.py                 # 默认生成 ARM32 + ARM64、Launcher 和 ZIP
python validate_package.py      # ELF/Launcher/示例 ROM/ZIP 校验
```

输出：`build/bin/mpc-nes-arm32`、`build/bin/mpc-nes-arm64`、`dist/Launchers/NES/`、
`dist/MPC-NES-MPC-One.zip`、`build-info.json`。最终 ARM64 二进制 3,039,920 字节，SHA-256 记录在
`build-info.json`。`build.py` 对前端开启警告、对 QuickNES 原源码关闭警告；两个目标都是静态
musl ELF（armv7hf EABI5 与 aarch64）。

### 仓库结构

- `src/main.c` — ROM 浏览器、模拟循环、SRAM 存取、音频队列节拍。
- `src/mpc_video.c` — DRM/KMS、双缓冲、异步 page flip、旋转。
- `src/nes_render.c` — QuickNES 索引帧到 XRGB8888 的整数缩放。
- `src/mpc_audio.c` — ALSA PCM 设备设置与音频线程/环形缓冲。
- `src/mpc_input.c`、`src/mpc_controls.c`、`src/mpc_midi.c` — raw MIDI pad/按钮、改键与背光分区。
- `src/mpc_ui.c`、`src/font8x8_basic.h` — ASCII 位图字体、UTF-8 解码、Unifont 字形渲染、
  文件名截断与绘制辅助。
- `vendor/quicknes/` — 内嵌 QuickNES `nes_emu` C 源码、RetroArch MIT 字节序头文件、
  GPL 许可证与来源说明 `SOURCE.txt`。
- `vendor/unifont/` — GNU Unifont 18.0.02 的 BMP 位图数据（`unifont_bmp.bin`，65,536 个码位）、
  许可证、来源说明，以及 `tools/make_unifont_bmp.py` 生成脚本。
- `launcher/` — `launch.sh`、`launcher.json`、70×70 NES 手柄图标、快速 README、默认
  `controls.cfg`、MIT 示例 ROM 及许可。
- `docs/` — 真机菜单/游戏截图与验证日志摘录。
- `dist/` — 暂存的 `Launchers/NES` 和最终发布 ZIP。
- `LICENSE` — 本发行版的顶层 GPL-2.0 许可证文本；上文所述 `vendor/quicknes/`、
  `launcher/MPC-PORT-LICENSE.txt` 和 `launcher/roms/` 中的组件许可见各自文件。

### 已做验证

- `test.py` 通过：默认/覆盖映射解析，MIDI running-status 与压力消息解析。
- `validate_package.py` 通过：脚本、70×70 PNG、ARM32/ARM64 ELF 类型/静态检查、build-info
  哈希、iNES 示例 ROM 魔数与 SHA-256、ZIP CRC 一致性。
- **Gen 2 ROM 浏览器回归测试（v1.0.1）**：使用真实的 **1374 个 `.nes` 文件**库（旧版本上限
  64 项）验证，日志报告 `1374 .nes file(s)`，界面显示 `1 / 1374`。从 DRM 抓取的截图显示
  中文游戏名正常渲染（如 `1942-v1[高伟].nes`、`1943 中途岛海战(大字体)[高伟].nes`）；
  ASCII 与中文混排、超过一行宽度的名称按 UTF-8 码位边界截断并加省略号。截图：
  [`docs/screenshot-nes-unicode-1374.png`](docs/screenshot-nes-unicode-1374.png)。
- **QEMU ARM32**（Debian 6.1.0-50-armmp，Cortex-A15，virtio-gpu）：ARM32 二进制加载
  `falling.nes`，在 1280×800 @75 Hz 双缓冲 page flip 输出上运行 120 帧，`core error_count=0`，
  退出码 0（`MPC_NES_VM_EXIT=0`）。虚拟机内没有控制器/ALSA，因此音频和输入未启用；该测试
  验证 32 位 CPU/视频/核心路径，音视频输入和 LED 由下面的 G2 真机测试覆盖。日志：
  [`docs/verification-qemu-arm32.log`](docs/verification-qemu-arm32.log)。
- **MPC One Gen 2 真机**：
  - `/dev/dri/card0`: `800x1280 @ 60.1 Hz scanout, stride 3200, double-buffered page flip,
    rotation 90 -> 1280x800 upright`。
  - 本次启动 `/dev/snd/pcmC0D0p`: `44100 Hz, 2 ch, S32_LE, period 256, buffer 1024`；
    环形缓冲预填充 2940 帧（~66 ms）。
  - `/dev/snd/midiC1D0`: `id='USB MIDI' name='MPC One+ Pro' sub='MPC Studio Live Public'
    subdevices=2/3`；`functional pad backlights enabled (model 0x00)`；`controller ready`。
  - `nes-starter-kit.nes`：262,160 字节、iNES 魔数，成功加载；`mapper=18` 是核心记录的原始
    flags（iNES mapper 1 / MMC1，256 KiB PRG + 128 KiB CHR）。
  - 900 帧与 1800 帧自动运行：退出状态 0、**core error_count=0**、正常恢复 `acvs=active`；
    1800 帧性能：**60.24 fps**，平均 16,601 µs/帧（emu 57 µs、audio 3 µs、render 520 µs、
    present 2,770 µs，其余为节拍休眠）；音频 **0 欠载、0 丢弃**，队列写入 1,320,982 帧。
  - 真机 DRM 截图：[ROM 菜单](docs/screenshot-nes-menu.png)、
    [自带游戏标题画面](docs/screenshot-nes-game.png)。
  - 日志摘录：[docs/verification-mpc-one-g2.log](docs/verification-mpc-one-g2.log)。
- 之前“同步 page flip”版本在 G2 上实测 57.53 fps、531 次欠载（音频断续）；上面的异步刷新 +
  音频队列设计就是修复，现已作为最终版本。

### 已知限制

- 仅在 MPC One Gen 2（ACVA3）真机验证。ARM32 Gen 1 已构建并打包，但最新音频/输入改动未在
  实体 Gen 1 上复测；其他 MPC/Force 型号未测。
- 兼容性受 QuickNES mapper 集合限制；特殊 mapper/外设（光枪、Famicom Disk、VS System、
  扩展音频）不保证。不支持的 ROM 会在浏览器中显示核心错误文本。
- 没有即时存档 UI、作弊、倒带、联机、双手柄或音视频设置；已实现电池 SRAM 自动保存
  （`.sav`），未实现即时存档。
- 游戏内按 **pad 15** 可返回 ROM 浏览器（会先保存电池 SRAM）；没有屏幕上的“退出到菜单”
  提示，若改了 pad 15，可在 `controls.cfg` 把 `menu` token 分配给其他 pad。
- 音频管线总延迟约 90 ms（环形预填充 66 ms + ALSA 缓冲 23 ms），为免卡顿而取此值；DSI
  面板 60.1 Hz 与 NES NTSC 60.0988 Hz 略有差异，显示可能偶尔跳帧。
- ROM 浏览器支持 UTF-8 BMP 码位（Unifont）；BMP 之外的字符（大多数 emoji）及非法 UTF-8
  字节显示为 `?`。
- 第三方 Launcher 以 MPC 应用权限运行；请先备份工程和存储介质。

### 许可与致谢

- **QuickNES 0.7.0** © Shay Green / blargg 及贡献者；`nes_emu` 各文件为
  LGPL-2.1-or-later，仓库 `LICENSE` 为 GPL-2.0；来源见
  [`vendor/quicknes/SOURCE.txt`](vendor/quicknes/SOURCE.txt)。
- `retro_endianness.h` / `retro_inline.h` © The RetroArch team，MIT。
- **NES Starter Kit** 示例 ROM 与许可 © igwgames，MIT；见
  [`launcher/roms/NES-STARTER-KIT-LICENSE.txt`](launcher/roms/NES-STARTER-KIT-LICENSE.txt)。
- **GNU Unifont 18.0.02** BMP 字形数据：SIL Open Font License 1.1 及 GPL-2.0-or-later 的
  GNU 字体嵌入例外；见 [`vendor/unifont/LICENSE.txt`](vendor/unifont/LICENSE.txt)。
- `font8x8_basic.h` 作者 Daniel Hepper（Public Domain），基于 Marcel Sondaar/IBM VGA 字体。
- MPC 平台/前端代码与 Launcher 脚本：GPL-2.0-or-later；见
  [`launcher/MPC-PORT-LICENSE.txt`](launcher/MPC-PORT-LICENSE.txt)。平台方案与输入经验复用
  [MPC DOOM 移植](https://github.com/iXeor/DOOM_MPC)。
- 控制器/LED SysEx 细节来自公开社区工作：TheKikGen/MPC-LiveXplore、
  nzimas/granola-openmpc、mpc-addin-remote。不包含 Akai 固件或专有代码。
