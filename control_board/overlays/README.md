# ST7796S / FT6336U on BeagleBone Black + Bela

## Decision and required rewiring

Use `BBB-ST7796S-FT6336U-00A0.dts` with a **standard Bela cape and legacy Linux 4.14**.
Keep Bela's main overlay. Do **not** load `BB-BELA-CTAG-SPI-00A0.dtbo` alongside this overlay.
Disable HDMI video/audio boot overlays. Keep eMMC enabled.

Two wires in the original repo mapping must move, with power disconnected:

- **TP_INT: P9.16 → P9.11 (GPIO0_30)**. P9.16 is Bela digital channel 10; the PRU may access it without Linux GPIO ownership checks. Keep UART4 disabled because P9.11 is its RX pin.
- **TP_RST: P9.23 → P8.40**. P9.23 is physically connected to `SPI_DAC_CLR/` on the Bela Rev B schematic, even though the examined Bela DT does not claim its pad. Touch reset must not clear Bela's analog outputs. Avoid it on all supported revisions rather than relying on the installed revision.

This is not an overlay that makes the old wiring safe. Do not run an old tester binary after rewiring.
The pin table and tester defaults below must match the physical wiring.

| Module signal | BBB header | GPIO bank/line | Legacy sysfs GPIO | Pad offset / mux |
| --- | --- | --- | --- | --- |
| LCD_BL / LED | P8.13 | gpio0 / 23 | 23 | 0x024 / 0x07 |
| LCD_CS | P8.17 | gpio0 / 27 | 27 | 0x02c / 0x17 |
| LCD_DC / LCD_RS | P8.19 | gpio0 / 22 | 22 | 0x020 / 0x07 |
| SPI_MISO / SDO | P8.14 | gpio0 / 26 | 26 | 0x028 / 0x37 |
| SPI_MOSI / SDI | P8.35 | gpio0 / 8 | 8 | 0x0d0 / 0x07 |
| SD_CS | P8.31 | gpio0 / 10 | 10 | 0x0d8 / 0x17 |
| LCD_RST | P8.37 | gpio2 / 14 | 78 | 0x0c0 / 0x07 |
| SPI_SCL / SCK | P8.36 | gpio2 / 16 | 80 | 0x0c8 / 0x07 |
| TP_INT / CTP_INT | **P9.11** | gpio0 / 30 | **30** | 0x070 / 0x37 |
| TP_RST / CTP_RST | **P8.40** | gpio2 / 13 | **77** | 0x0bc / 0x07 |
| TP_SCL / CTP_SCL | P9.24 | I2C1 SCL | — | Retain Bela configuration |
| TP_SDA / CTP_SDA | P9.26 | I2C1 SDA | — | Retain Bela configuration |

Offsets are relative to the AM335x pinmux register base `0x44e10800`, not absolute addresses.
`0x07` means mode 7 with pull-down; `0x17` means mode 7 with pull-up; `0x37` adds the input receiver.
Mux values do **not** set GPIO direction or output level. SPI requests its own GPIOs; userspace sets the control GPIO directions.
Legacy global GPIO numbers above assume the original AM335x numbering; verify gpiochip bases on the target image.

## Why this avoids Bela resources

The [Bela pin allocation][bela-pins], [Bela overlay source][bela-tree],
[BBB pin tables][bbb-pins], and [Bela Rev B2 schematic, sheet 3][bela-schematic] are the authority, not generic BBB SPI tutorials.

- McSPI0 on P9.17/18/21/22 serves Bela analog I/O, with ADC CS on P9.15. Do not enable a generic SPI0 overlay there.
- Native SPI1 on P9.28/29/30/31 overlaps Bela McASP audio. Do not enable a generic SPI1 overlay there.
- The selected SPI wiring is **GPIO bit-banged SPI**, not a remappable native SPI controller. This preserves the repo's existing SPI wiring.
- Bela's optional CTAG overlay uses P8.14/17/31 and creates `/spi_gpio`. It conflicts even on a board with no CTAG cape attached. U-Boot overlay application merges nodes; it is not conflict arbitration. `exclusive-use` is not a reliable U-Boot safety check.
- P8.26 is **not** a safe replacement: `reference/Bela/bela_hw_settings.h` defines it as amplifier mute.
- Avoid eMMC pins, Bela's 16 digital pins, the Bela button, multiplexer pins P8.41–46, and Rev C pins P8.32/33/34/38. The chosen ten GPIO pads do not intersect the examined Bela overlay's pin groups.
- P8.31/35/36/37/39/40 overlap BBB LCD/HDMI functions. The display overlay disables LCDC and disables the ten matching cape-universal pinmux helpers. Do not enable another UART/PWM/PRU/HDMI overlay on these pads later.
- P9.24/26 already provide Bela I2C1. Do not replace its pinctrl group, clock rate, or enable a competing UART1 overlay. Bela's codec is on I2C2, not this bus.

The overlay exposes **one LCD spidev**, holds SD_CS physically high with a GPIO hog, and creates no SD device.
Leave the SD socket empty during bring-up. LCD D/C, reset, BL, touch reset and touch INT remain userspace-owned.
No kernel LCD, framebuffer, DRM panel or `edt-ft5x06` node is instantiated: the existing Rust tester uses `mipidsi` and `ft6336u-driver`.
Thus success does **not** create `/dev/fb0` or a touchscreen `/dev/input/event*`, and does not put the webapp on the panel.
Do not bind a kernel touch driver and access the same controller through i2c-dev concurrently.

### Kernel compatibility boundary

This DTS intentionally follows the [Linux 4.14 spi-gpio binding][gpio-binding] and Bela CTAG precedent:
`gpio-sck`, `gpio-mosi`, `gpio-miso`, `num-chipselects`, and literal `compatible = "spidev"`.
The [4.14 driver][gpio-driver] handles active-low CS with raw GPIO values; flags `0` are intentional here.
Do not mechanically change them to `GPIO_ACTIVE_LOW` based on a modern binding example.
The [4.14 spidev driver][spidev-driver] can warn `buggy DT: spidev listed directly in DT` and still bind.
That specific legacy warning is distinct from a probe failure.

This is **not** a portable modern-kernel overlay: descriptor-based spi-gpio versions use different property names/polarity handling,
and newer spidev drivers reject generic compatibles. For another kernel, inspect its actual driver before installation;
do not fake another chip's compatible to obtain spidev. Images before Bela v0.3.4 use a different loading mechanism and are not the boot target here.

## Repository integration

`deploy.py` already builds this DTS to `build/overlays/BBB-ST7796S-FT6336U-00A0.dtbo`, builds the tester,
and copies both to Bela. It **does not edit uEnv.txt or activate the overlay**. Do not use the full deployment
as the initial hardware test: it stops/restarts the synth stack and also deploys unrelated components.
Always compile from the DTS; do not install the older adjacent `.dtbo` from the source directory.

The tester defaults now match the table (D/C 22, LCD reset 78, touch reset 77, INT 30).
Its old MISO sysfs export and register preflight were removed: spi-gpio owns MISO, so an independent export can fail with EBUSY.
The old separate write/read calls also released CS between command and read and omitted register-specific dummy clocks;
those results were not a reliable controller-ID test. Visible patterns and scoped bus traces are the display acceptance evidence.
Touch waits 300 ms after reset, matching the FT6336U datasheet's startup interval.
The LCD initialization enables display inversion (`INVON`, 0x21), required by this panel for correct pixel colors.
Black text on a white background instead of white text on black indicates the wrong inversion setting;
this is separate from the RGB/BGR color-order setting.
The panel's base orientation also compensates for horizontal mirroring so text reads normally; requested rotation
is applied on top of that correction.

## Reusable driver bindings

`tools/display_touch_tester` also provides a `#![no_std]` library with independent
`display` and `touch` modules. Synchronous bindings use `embedded-hal`; the optional
`async` feature adds native `embedded-hal-async` bindings. Neither driver module
requires an allocator, Tokio, or any particular executor.

- `display::init` initializes the synchronous ST7796 driver. The caller owns its SPI
  interface and scratch buffer; the Linux tester now borrows a stack buffer instead
  of leaking one. Panel inversion and horizontal-mirror compensation are retained.
- `display::asynchronous::init` uses the [runtime-independent `lcd-async` driver][async-display].
  Its asynchronous transfers accept borrowed pixel buffers, including partial
  rectangles; a heap-allocated or full-screen framebuffer is not required.
- `touch::Touchscreen` provides synchronous FT6336U I2C access.
  `touch::asynchronous::Touchscreen` provides native async I2C reads and mode control.
  Both use the same touch report types and coordinate transforms.
- GPIO setup, reset sequencing, Linux IRQ deadlines/cleanup, device discovery, and
  the diagnostic UI remain in the `linux`-feature tester binary. The `async` feature
  does not wrap blocking Linux I/O in an async function.

The default `linux` feature retains the existing tester CLI. For bare-metal use,
disable default features and enable `async` only when needed. From the repo root:

```sh
cargo check -p display_touch_tester --no-default-features --lib \
  --target thumbv7em-none-eabihf
cargo check -p display_touch_tester --no-default-features --features async --lib \
  --target thumbv7em-none-eabihf
```

[async-display]: https://docs.rs/lcd-async/0.1.3/lcd_async/

## Staged bring-up

Stop at the first failed gate. Save logs, wiring photos and logic-analyzer captures with the kernel/image/cape revision.
Commands marked **board** run as root on Bela; commands marked **WSL** run from `/mnt/c/projects/bass_synth`.
Do not change boot files or reboot without a recoverable SD image and access to BELABOOT or a 3.3 V debug UART.

### 1. Inventory and establish a baseline — no display attached

**Board:**

```sh
uname -a
cat /etc/dogtag
grep 'Bela image' /etc/motd
findmnt
lsblk -f
find /boot -maxdepth 3 -name uEnv.txt -print
ls /proc/device-tree/chosen/overlays
ls -l /dev/spidev* /dev/i2c-*
cat /sys/kernel/debug/gpio
```

Locate the **actual BELABOOT uEnv.txt**, not an unused copy under `/boot`.
Copy it to the host and make a sibling backup before editing. Record the active `dtb=`/`uname_r=` and every overlay line.
Record the cape revision from its silkscreen; confirm no CTAG or other cape requires the proposed pins.
Export the effective tree with `dtc -I fs -O dtb -o /root/bela-before-display.dtb /sys/firmware/devicetree/base`.
Copy this and the actual base DTB plus loaded overlay binaries to the host.
If debugfs is not mounted, mount it at `/sys/kernel/debug` before GPIO/pinmux inspection.

Inspect `/boot/config-$(uname -r)` (or `/proc/config.gz`) for `CONFIG_SPI`, `CONFIG_SPI_GPIO`, `CONFIG_SPI_SPIDEV`,
`CONFIG_I2C_CHARDEV` and `CONFIG_GPIO_SYSFS`; module builds are acceptable. Load missing modules before testing.
Verify the installed driver is the legacy spi-gpio implementation described above, not just a version string with unknown backports.

Run the current synth with its normal analog/digital configuration, save CPU/underrun logs, and check audio, analog inputs/outputs,
Bela button and amplifier mute. This is the comparison baseline; disabling Bela digitals is not the solution to a wiring conflict.

**Pass:** known image/kernel/boot source/cape revision, recovery path, and a working Bela baseline.

### 2. Electrical inspection and rewiring — power off

Confirm the exact module SKU and PCB revision. The repo names ST7796S + FT6336U but does not establish the module revision.
The [LCDWIKI MSP4031 page][module] is a matching controller/resolution reference, **not proof that this is the installed module**.
Check its [schematic][module-schematic] against the actual board.

- Rewire both touch control wires as above. Check continuity and header orientation; do not count pins from a rotated photo.
- BBB signals are **3.3 V only**, never 5 V tolerant. Never drive a BBB pin when BBB is unpowered or held in reset.
- For an MSP4031 matching the linked schematic, start with module **VCC = 3.3 V**. Its I2C level-shifter host-side pull-ups connect to module VCC; supplying the module at 5 V can put 5 V on BBB SDA/SCL. A vendor's “5 V compatible” claim does not make that safe.
- Budget the display/backlight current with the Bela cape attached. The reference module specifies about 103 mA backlight current.
  Do not assume spare capacity on BBB's 3.3 V rail. Use a suitably budgeted, sequenced supply and common ground; prevent back-powering through signals.
- BL must drive the module's control/transistor input, **not raw LED current**. Confirm BL polarity and circuitry on the actual module.
- Confirm I2C pull-ups terminate at 3.3 V and idle SDA/SCL/INT/MISO do not exceed 3.3 V. Account for Bela's existing I2C pull-ups before adding any.
- Fit external pull-ups on active-low LCD_CS and SD_CS if not present. Pad pulls and a Linux hog do not guarantee deselection during reset/U-Boot.
  Verify reset defaults against the module's power sequence. Keep leads short, include good ground returns, and leave SD empty.

**Pass:** continuity, no shorts, safe rails/levels/current, and both chip selects inactive during boot.

### 3. Compile and dry-apply before changing boot

**WSL:**

```sh
mkdir -p build/overlays
dtc -@ -I dts -O dtb \
  -o build/overlays/BBB-ST7796S-FT6336U-00A0.dtbo \
  control_board/overlays/BBB-ST7796S-FT6336U-00A0.dts
```

Use `fdtoverlay` to reproduce the **proposed complete boot order** with the actual board artifacts:
base DTB, retained boot overlays (including main Bela), then the freshly compiled display overlay.
Exclude CTAG-SPI, the previous display overlay and HDMI overlays. Example shape:

```sh
fdtoverlay -i base.dtb -o bela-and-display.dtb \
  BB-BELA-00A0.dtbo build/overlays/BBB-ST7796S-FT6336U-00A0.dtbo
dtc -I dtb -O dts -o bela-and-display.dts bela-and-display.dtb
```

The example filenames stand for the files copied in stage 1; include every retained overlay in its real order.
Do not apply to the running tree if it already contains the old display/CTAG nodes: DT overlays merge and cannot reliably delete their old properties/children.
On `4.14.108-ti-xenomai-r143`, use U-Boot loading, not runtime configfs overlays:
the configfs loader can NULL-dereference in `__of_overlay_create` even for a DTBO that successfully dry-merges.
After a kernel Oops, reboot before further hardware testing; do not retry the runtime loader.
Compare the merged tree to the original for enabled pad owners and GPIO consumers. Ensure McASP, PRUSS, McSPI0, I2C1/I2C2 and eMMC remain unchanged;
LCDC is disabled, the ten pin helpers are disabled, `/spi_gpio` has only channel 0, and GPIO0_10 is hogged high.
A successful `fdtoverlay` resolves references but **does not** prove exclusive pin ownership, GPIO availability or successful kernel probes.

Build just the tester (requires the mounted `/mnt/bela` sysroot and repo cross-toolchain):

```sh
cd tools/display_touch_tester
cargo build --locked --release --target armv7-unknown-linux-gnueabihf
```

Copy the resulting `target/armv7-unknown-linux-gnueabihf/release/display_touch_tester` from the workspace root,
and the built overlay, to the board. Install the overlay under `/lib/firmware/` and the tester under `/root/bass_synth/`.

**Pass:** fresh DTS compilation, successful target-tree merge, resource comparison, and a fresh ARM tester binary.

### 4. Boot with the new overlay, initially without running the synth

Follow [Bela's legacy overlay procedure][boot]. In the backed-up BELABOOT uEnv.txt:

- Preserve `enable_uboot_overlays=1`, the actual base DTB, and the **main Bela overlay**.
- Comment out `BB-BELA-CTAG-SPI-00A0.dtbo` and any older display entry. If CTAG hardware is required, this wiring is not compatible; do not proceed.
- Set `disable_uboot_overlay_video=1` and `disable_uboot_overlay_audio=1` where supported by this image's U-Boot scripts;
  remove explicit HDMI overlay entries too. Do not set `disable_uboot_overlay_emmc`.
- Add `uboot_overlay_addr4=/lib/firmware/BBB-ST7796S-FT6336U-00A0.dtbo` **only if slot 4 is unused and after the retained overlays**.
  Otherwise use a later supported free slot. Never overwrite another required overlay line.

Stop `bass_synth_stack.service` and disable its boot start for this session, recording its prior enabled state.
Also stop/disable any separate Bela IDE run-on-boot project; inventory it rather than assuming the repo service is the only audio process.
This is a temporary diagnostic isolation, not a requirement of normal operation. Sync and reboot gracefully; watch U-Boot if a serial console is available.

**Board, after reboot:**

```sh
ls /proc/device-tree/chosen/overlays
dmesg | grep -Ei 'spi|gpio|pinctrl|i2c|bela|pruss|mcasp|fail|error'
cat /sys/kernel/debug/gpio
cat /sys/kernel/debug/pinctrl/*/pinmux-pins
cat /sys/kernel/debug/pinctrl/*/pins
for device in /sys/bus/spi/devices/spi*; do
  printf '%s -> ' "$device"
  readlink -f "$device/of_node"
done
i2cdetect -l
for bus in /sys/class/i2c-adapter/i2c-*; do
  printf '%s -> ' "$bus"
  readlink -f "$bus/device/of_node"
done
```

Do not guess `/dev/spidev3.0` or assume the sole visible spidev is the LCD: identify the node whose DT path is `/spi_gpio/channel@0`.
Set `LCD_SPI` to its actual `/dev/spidevX.0` path for the following stages.
Identify I2C1 at AM335x address `0x4802a000`; normally it is `/dev/i2c-1`. Set `TOUCH_I2C` to that actual path.
The tester accepts an explicit `--i2c` override if numbering differs.

**Pass:** main Bela and display overlay present, no CTAG overlay, correct pad values, no pinctrl/GPIO/probe conflicts,
SD_CS physically high, exactly one LCD chip select under `/spi_gpio`, and both selected device nodes accessible.
Do not export SPI-owned GPIOs 8/26/27/80 or the SD GPIO 10 through sysfs.

### 5. Touch only

**Board:**

```sh
/root/bass_synth/display_touch_tester --skip-display \
  --i2c="$TOUCH_I2C" --touch-reset-gpio=77 --touch-int-gpio=30 \
  --duration-seconds=60
```

The [FT6336U datasheet][touch-datasheet] specifies active-low reset and startup reporting time of at least 300 ms.
The tester pulses reset low for 20 ms and waits 300 ms after release.
Check reset and INT on a scope. Expect I2C transactions at **7-bit address 0x38** (0x70/0x71 are the shifted write/read bytes).
Require stable chip/firmware IDs, zero touches at rest, sensible changing coordinates for a finger, release back to zero,
and two reported contacts if supported by the module. Lift one finger while keeping the other down and moving;
require the remaining contact to keep tracking, then lift it and require zero contacts.
Check each corner and center. Log raw coordinates before adding transforms.
Without `--touch-interrupt`, the tester periodically reads I2C and samples INT as a diagnostic; this does not prove GPIO interrupt delivery.

#### Interrupt-driven test

First verify P9.11 is GPIO0_30 (GPIO30), input-only, with UART4 disabled, a 3.3 V pull-up and a valid idle-high level.
The overlay selects input pull-up (`0x37`); verify the live pad configuration before testing.
Never drive INT as an output to test it. Check continuity from module CTP_INT to the actual header pin,
a shared analyser ground, and voltage levels before blaming missing GPIO events on software.
For an INT capture, record at least one second at 1 MHz while pressing, dragging and releasing;
label the probe location explicitly. Clock-like microsecond spikes are not evidence of valid touch-report IRQs.

Add `--touch-interrupt` to either touch-only or combined commands. The tester configures FT6336U `G_MODE=0x01`
and waits on both GPIO INT edges, including the return to idle on release. `--poll-ms` is ignored in this mode.
There is one startup report read to handle a finger already down, then every report read requires a GPIO notification.
There is no periodic I2C fallback while idle. Events received during SPI drawing remain pending for the next read;
several hardware edges can coalesce into one notification.

First run a short touch-only test without touching the screen:

```sh
/root/bass_synth/display_touch_tester --skip-display --touch-interrupt \
  --i2c="$TOUCH_I2C" --touch-reset-gpio=77 --touch-int-gpio=30 --duration-seconds=2
```

Expect `gpio_events=0, report_reads=1, startup_reads=1` in the IRQ summary. Then run a longer combined test,
checking single-finger motion, two-to-one-to-zero contact transitions, and prompt release detection.
A sampled INT level may already be high by the time a pulse is serviced; GPIO notifications, not a low level,
are the evidence of interrupt delivery.

Normal completion and Rust error returns restore the previous GPIO edge setting and controller interrupt mode.
Forced process termination bypasses that cleanup. Keep this test in a non-RT process, never Bela's audio/MIDI threads.

For an I2C failure, inspect the selected bus, rail, pull-ups, reset release and ACK at 0x38 in that order.
If needed, use a targeted `i2ctransfer`/register read only at 0x38 after reset. Do **not** scan/write arbitrary registers across Bela's codec bus,
run an indiscriminate `i2cdetect -y`, or use forced access against an already bound kernel driver.

**Pass:** repeatable reset/startup, stable identification, idle/release behavior and correct raw touch motion independent of LCD operation.

### 6. LCD only, with a logic analyzer

**Board:**

```sh
/root/bass_synth/display_touch_tester --skip-touch --spi="$LCD_SPI" \
  --dc-gpio=22 --display-reset-gpio=78 --backlight-gpio=23 \
  --spi-mode=0 --speed-hz=1000000 --duration-seconds=30
```

The default LCD-only test clears the whole panel to black once and draws red (top-left), blue (top-right),
green (bottom-left), and white (bottom-right) circles, plus readable white text at the top and center.
Confirm all four colors and positions; this detects mirroring as well as RGB/BGR errors.
The optional `--solid-test` flag still runs full-screen color fills before drawing the corner pattern.
Check active-low LCD reset, CS low only during LCD transfers, mode-0 idle-low clock, MSB-first bytes, and D/C low for commands/high for pixels.
Keep SD_CS high throughout. Measure SCK and transfer duration rather than trusting the requested frequency:
legacy spi-gpio uses `spidelay()` as a no-op and clocks as fast as software allows, so `--speed-hz` is not a precise electrical clock limiter.
Do not promise that lowering it will actually slow this driver.

A full 320×480 RGB565 frame is 307,200 bytes: 2.46 seconds of payload even at a true 1 Mbit/s, before GPIO/ioctl overhead.
Allow time for all fills; do not interpret the tester's post-initialization duration as a timeout on initialization itself.

If blank: check backlight circuitry separately from LCD data; then reset, CS, D/C, clock and MOSI.
`--minimal-display-init --skip-touch` is an electrical diagnostic that sends sleep-out/display-on without full drawing; a lit panel is not a pass.
Compare mipidsi's initialization with the **actual panel vendor's sequence** ([reference MSP4031 sequence][panel-init]);
power/gamma/inversion defaults can be panel-specific. Swap `--color-order=rgb` only if red/blue are reversed; do not randomly change SPI mode and wiring together.
MISO may be absent from a write-only panel variant. Optional ID reads must honor its command, dummy cycles and CS-continuity requirements;
all-zero/all-one reads do not by themselves establish a dead panel.

**Pass:** four correctly colored corner circles, normally readable top and center text, no corruption,
and captured bus timing matching the commands.

### 7. Combined mapping and Bela coexistence

Run both paths with explicit device selection and safe control GPIOs:

```sh
/root/bass_synth/display_touch_tester --spi="$LCD_SPI" --i2c="$TOUCH_I2C" \
  --dc-gpio=22 --display-reset-gpio=78 --backlight-gpio=23 \
  --touch-reset-gpio=77 --touch-int-gpio=30 --duration-seconds=300
```

Verify green marker trails at four corners and center, then two-finger motion and release.
Touch markers are small filled squares, sent as one rectangular SPI region each. The status header is not
repainted on every movement; the final log reports average and maximum marker-drawing time.
Trails remain visible when the test finishes.
Use `--touch-swap-xy`, `--touch-invert-x`, `--touch-invert-y` to align touch; save the chosen flags.
For 90/270 degree display tests pass matching logical width/height and verify actual corners rather than assuming LCD rotation transforms touch coordinates.

Restore and start the original audio project/stack only after the isolated tests pass.
Repeat simultaneous drawing/touch activity under the normal synth/MIDI/analog/digital workload for at least ten minutes.
Compare underruns, audio quality, analog outputs and CPU load to stage 1; verify digital channel 10 and amplifier mute still work.
Confirm touch resets no longer clear analog output and the SD line never selects a card.
Run UI/I2C/SPI access only in a non-RT process; never perform it in `render()` or the RT MIDI thread.
Bit-banged full-frame redraws can be too expensive for the intended UI even with no electrical conflict; measure real update latency and use the result as an acceptance gate.
Do not solve a performance failure by claiming a Bela native SPI bus.

Finally perform a graceful reboot and a cold boot with the combined configuration; repeat basic touch/display/audio checks.
Restore the prior service enablement, not a blanket enable of every service.

**Pass:** acceptable UI latency under the intended workload, no additional audio underruns, intact Bela I/O, and repeatable cold/warm startup.

## Rollback

If boot, audio or pin ownership regresses, stop testing and power off safely. Restore the saved BELABOOT uEnv.txt using the host/card reader
(or serial console), remove the display overlay entry, and restore the previous overlay/service configuration.
Disconnect the display before returning to the original wiring/CTAG configuration. Reboot and rerun the stage-1 baseline.
Deleting `/lib/firmware/*.dtbo` alone does not unload an active boot overlay. Do not hot-unload a GPIO hog or SPI controller while userspace is using it.

## Research and validation limits

Research date: 2026-12-12. SSH to `root@192.168.1.21` timed out; `/mnt/bela` was unavailable.
The active boot tree, installed kernel/backports, cape/module revisions, electrical behavior and visible panel operation could not be inspected.
Therefore this is a source-validated design with explicit target-hardware acceptance gates, not a claim of a working screen.

[bela-pins]: https://learn.bela.io/using-bela/technical-explainers/pins-used-by-bela/
[bela-tree]: https://github.com/BelaPlatform/bb.org-overlays/blob/1d5cd68051620b2e96f8df6e03dce87eb7bae422/src/arm/BB-BELA-00A1.dts
[bela-schematic]: https://github.com/BelaPlatform/bela-hardware/blob/master/cape/bela_cape_rev_B2.pdf
[bbb-pins]: https://docs.beagleboard.org/boards/beaglebone/black/ch07.html
[gpio-binding]: https://github.com/torvalds/linux/blob/v4.14/Documentation/devicetree/bindings/spi/spi-gpio.txt
[gpio-driver]: https://github.com/torvalds/linux/blob/v4.14/drivers/spi/spi-gpio.c
[spidev-driver]: https://github.com/torvalds/linux/blob/v4.14/drivers/spi/spidev.c
[boot]: https://learn.bela.io/using-bela/technical-explainers/device-tree-overlays/#image-v034-or-above
[module]: https://www.lcdwiki.com/4.0inch_Capacitive_SPI_Module_ST7796
[module-schematic]: https://www.lcdwiki.com/res/MSP4030_MSP4031/4.0inch_SPI_Module_MSP4030_MSP4031_Schematic.pdf
[touch-datasheet]: https://www.lcdwiki.com/res/MSP4030_MSP4031/DFT6336UDataSheetV1.1.pdf
[panel-init]: https://www.lcdwiki.com/res/MSP4030_MSP4031/ST7796_Init.txt

### Offline verification performed

- Compiled the display DTS with WSL `dtc -@`: no warnings.
- Compiled [BeagleBoard's pinned 4.14 trees][base-tree] `am335x-boneblack-uboot` and `am335x-boneblack-uboot-univ`.
- Applied Bela `BB-BELA-00A1` at revision `1d5cd68051620b2e96f8df6e03dce87eb7bae422`, then this display overlay with `fdtoverlay`: both merged successfully.
- Inspected the resulting binary trees: all ten display pad offsets are disjoint from every pin group in that Bela overlay;
  McSPI0, I2C1, I2C2, McASP0, PRUSS and both MMC subtrees remain unchanged. Confirmed the ten disabled helpers,
  disabled LCDC, SPI GPIO mapping, single LCD child and SD deselect hog.
- Existing upstream trees produce their own dtc warnings, retained separately in `/tmp/bela-display-research`; these are not display-overlay compiler warnings.
- Ran `cargo test --locked --target x86_64-unknown-linux-gnu -p display_touch_tester`: all nine remaining tests passed.
  Launched the host tester with `--help` and observed the updated GPIO defaults/options.
  This checks the utility build/CLI, not ARM linkage or physical display/touch operation.

These reference trees are not evidence of which DTB is installed on the unreachable board.
Repeat stage 3 with the target's actual artifacts before boot changes.

[base-tree]: https://github.com/beagleboard/BeagleBoard-DeviceTrees/tree/de9c2aefb18752054328d1ba5292799a48ccf12c
[ctag-tree]: https://github.com/BelaPlatform/bb.org-overlays/blob/1d5cd68051620b2e96f8df6e03dce87eb7bae422/src/arm/BB-BELA-CTAG-SPI-00A0.dts
