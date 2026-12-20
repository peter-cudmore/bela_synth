use std::env;
use std::fmt::Write as _;
use std::fs::{self, File};
use std::io::{self, Read as _, Seek as _, Write as _};
use std::os::fd::AsFd;
use std::path::PathBuf;
use std::process;
use std::thread;
use std::time::{Duration, Instant};

use anyhow::{anyhow, bail, Context, Result};
use embedded_graphics::mono_font::ascii::FONT_6X10;
use embedded_graphics::mono_font::MonoTextStyleBuilder;
use embedded_graphics::pixelcolor::Rgb565;
use embedded_graphics::prelude::*;
use embedded_graphics::primitives::{Circle, PrimitiveStyle, Rectangle};
use embedded_graphics::text::{Alignment, Text};
use embedded_hal::digital::{InputPin as _, OutputPin as _, PinState};
use ft6336u_driver::{GestureMode, TouchData, TouchPoint, TouchStatus, FT6336U};
use linux_embedded_hal::{Delay, I2cdev, SpidevDevice, SysfsPin};
use mipidsi::interface::SpiInterface;
use mipidsi::models::ST7796;
use mipidsi::options::{ColorInversion, ColorOrder, Orientation, Rotation};
use mipidsi::{Builder, Display};
use nix::errno::Errno;
use nix::poll::{poll, PollFd, PollFlags};
use spidev::{SpiModeFlags, SpidevOptions};
use sysfs_gpio::{Edge, Pin};

const DEFAULT_WIDTH: u16 = 320;
const DEFAULT_HEIGHT: u16 = 480;
const DEFAULT_DURATION_SECONDS: u64 = 30;
const DEFAULT_POLL_MS: u64 = 50;
const DEFAULT_SPI_SPEED_HZ: u32 = 1_000_000;
const DEFAULT_SPI_MODE: SpiModeFlags = SpiModeFlags::SPI_MODE_0;
const DEFAULT_TOUCH_I2C: &str = "/dev/i2c-1";
const DEFAULT_DISPLAY_DC_GPIO: u64 = 22; // P8.19
const DEFAULT_DISPLAY_RESET_GPIO: u64 = 78; // P8.37
const DEFAULT_DISPLAY_BACKLIGHT_GPIO: u64 = 23; // P8.13
const DEFAULT_TOUCH_RESET_GPIO: u64 = 77; // P8.40; P9.23 is Bela DAC clear on Rev B
const DEFAULT_TOUCH_INTERRUPT_GPIO: u64 = 30; // P9.11; P9.16 belongs to Bela
const DRAW_BUFFER_SIZE: usize = 512;
const ST7796_SLPOUT: u8 = 0x11;
const ST7796_DISPON: u8 = 0x29;

const USAGE: &str = "display_touch_tester

Usage:
  display_touch_tester [--spi=/dev/spidevX.Y] [--i2c=/dev/i2c-1] [options]

Options:
  --spi=PATH                  SPI device for the display. If omitted, auto-detects a single /dev/spidev* node.
  --i2c=PATH                  I2C device for the touch controller. Default: /dev/i2c-1.
  --duration-seconds=N        Run time before exit. Use 0 to run until interrupted. Default: 30.
  --poll-ms=N                 Touch polling interval in milliseconds; ignored with --touch-interrupt. Default: 50.
  --touch-interrupt           Wait for GPIO touch interrupts instead of periodic I2C polling.
  --speed-hz=N                Requested SPI clock, clamped to the overlay limit. Default: 1000000.
  --rotation=0|90|180|270     Display rotation. Default: 0.
  --color-order=rgb|bgr       Display color order. Default: bgr.
  --spi-mode=0|1|2|3          SPI mode for the display. Default: 0.
  --width=N                   Logical display width. Default: 320.
  --height=N                  Logical display height. Default: 480.
  --dc-gpio=N                 LCD D/C GPIO number. Default: 22.
  --display-reset-gpio=N      LCD reset GPIO number. Default: 78.
  --backlight-gpio=N          LCD backlight GPIO number. Default: 23.
  --touch-reset-gpio=N        Touch reset GPIO number. Default: 77 (P8.40).
  --touch-int-gpio=N          Touch interrupt GPIO number. Default: 30 (P9.11).
  --touch-swap-xy             Swap touch X/Y before mapping.
  --touch-invert-x            Mirror touch X across the display width.
  --touch-invert-y            Mirror touch Y across the display height.
  --solid-test                Cycle full-screen solid colors after init.
  --minimal-display-init      Use only reset + SLPOUT + DISPON, skipping mipidsi init and drawing.
  --skip-display              Skip the display test path.
  --skip-touch                Skip the touch test path.
  --help                      Show this help text.
";

type DisplayDriver = Display<SpiInterface<'static, SpidevDevice, SysfsPin>, ST7796, SysfsPin>;

#[derive(Clone, Debug)]
struct Config {
    spi_path: Option<PathBuf>,
    i2c_path: PathBuf,
    duration: Option<Duration>,
    poll_interval: Duration,
    touch_interrupt: bool,
    spi_speed_hz: u32,
    spi_mode: SpiModeFlags,
    rotation: Rotation,
    color_order: ColorOrder,
    display_width: u16,
    display_height: u16,
    dc_gpio: u64,
    display_reset_gpio: u64,
    backlight_gpio: u64,
    touch_reset_gpio: u64,
    touch_interrupt_gpio: u64,
    touch_swap_xy: bool,
    touch_invert_x: bool,
    touch_invert_y: bool,
    solid_test: bool,
    minimal_display_init: bool,
    skip_display: bool,
    skip_touch: bool,
}

impl Default for Config {
    fn default() -> Self {
        Self {
            spi_path: None,
            i2c_path: PathBuf::from(DEFAULT_TOUCH_I2C),
            duration: Some(Duration::from_secs(DEFAULT_DURATION_SECONDS)),
            poll_interval: Duration::from_millis(DEFAULT_POLL_MS),
            touch_interrupt: false,
            spi_speed_hz: DEFAULT_SPI_SPEED_HZ,
            spi_mode: DEFAULT_SPI_MODE,
            rotation: Rotation::Deg0,
            color_order: ColorOrder::Bgr,
            display_width: DEFAULT_WIDTH,
            display_height: DEFAULT_HEIGHT,
            dc_gpio: DEFAULT_DISPLAY_DC_GPIO,
            display_reset_gpio: DEFAULT_DISPLAY_RESET_GPIO,
            backlight_gpio: DEFAULT_DISPLAY_BACKLIGHT_GPIO,
            touch_reset_gpio: DEFAULT_TOUCH_RESET_GPIO,
            touch_interrupt_gpio: DEFAULT_TOUCH_INTERRUPT_GPIO,
            touch_swap_xy: false,
            touch_invert_x: false,
            touch_invert_y: false,
            solid_test: false,
            minimal_display_init: false,
            skip_display: false,
            skip_touch: false,
        }
    }
}

struct DisplayContext {
    driver: Option<DisplayDriver>,
    _backlight: SysfsPin,
}

struct TouchContext {
    driver: FT6336U<I2cdev>,
    interrupt: SysfsPin,
    events: Option<TouchInterrupt>,
    previous_mode: Option<GestureMode>,
}

struct TouchInterrupt {
    value: File,
    pin: Pin,
    previous_edge: Edge,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct ReportedTouch {
    raw_x: u16,
    raw_y: u16,
    mapped: Option<Point>,
}

#[derive(Clone, Debug, PartialEq, Eq)]
struct TouchSnapshot {
    touch_count: u8,
    interrupt_low: bool,
    points: [Option<ReportedTouch>; 2],
}

fn main() {
    if let Err(error) = run() {
        eprintln!("error: {error:#}");
        process::exit(1);
    }
}

fn run() -> Result<()> {
    let config = parse_args(env::args())?;

    if config.skip_display && config.skip_touch {
        log_status("nothing to do: both display and touch tests are disabled");
        return Ok(());
    }

    match (config.skip_display, config.skip_touch) {
        (false, false) => {
            let mut display = init_display(&config)?;
            let mut touch = init_touch(&config)?;
            run_touch_loop(&config, Some(&mut display), &mut touch)?;
        }
        (false, true) => {
            let mut display = init_display(&config)?;
            run_display_only(&config, &mut display)?;
        }
        (true, false) => {
            let mut touch = init_touch(&config)?;
            run_touch_loop(&config, None, &mut touch)?;
        }
        (true, true) => unreachable!(),
    }

    Ok(())
}

fn log_status(message: impl AsRef<str>) {
    println!("{}", message.as_ref());
    let _ = io::stdout().flush();
}

fn parse_args(args: impl IntoIterator<Item = String>) -> Result<Config> {
    let mut config = Config::default();

    for arg in args.into_iter().skip(1) {
        match arg.as_str() {
            "--help" | "-h" => {
                print!("{USAGE}");
                process::exit(0);
            }
            "--touch-interrupt" => config.touch_interrupt = true,
            "--touch-swap-xy" => config.touch_swap_xy = true,
            "--touch-invert-x" => config.touch_invert_x = true,
            "--touch-invert-y" => config.touch_invert_y = true,
            "--solid-test" => config.solid_test = true,
            "--minimal-display-init" => config.minimal_display_init = true,
            "--skip-display" => config.skip_display = true,
            "--skip-touch" => config.skip_touch = true,
            _ => {
                if let Some(value) = arg.strip_prefix("--spi=") {
                    config.spi_path = Some(PathBuf::from(value));
                } else if let Some(value) = arg.strip_prefix("--i2c=") {
                    config.i2c_path = PathBuf::from(value);
                } else if let Some(value) = arg.strip_prefix("--duration-seconds=") {
                    let seconds = parse_u64("duration-seconds", value)?;
                    config.duration = if seconds == 0 {
                        None
                    } else {
                        Some(Duration::from_secs(seconds))
                    };
                } else if let Some(value) = arg.strip_prefix("--poll-ms=") {
                    config.poll_interval = Duration::from_millis(parse_u64("poll-ms", value)?);
                } else if let Some(value) = arg.strip_prefix("--speed-hz=") {
                    config.spi_speed_hz = parse_u32("speed-hz", value)?;
                } else if let Some(value) = arg.strip_prefix("--spi-mode=") {
                    config.spi_mode = parse_spi_mode(value)?;
                } else if let Some(value) = arg.strip_prefix("--rotation=") {
                    config.rotation = parse_rotation(value)?;
                } else if let Some(value) = arg.strip_prefix("--color-order=") {
                    config.color_order = parse_color_order(value)?;
                } else if let Some(value) = arg.strip_prefix("--width=") {
                    config.display_width = parse_u16("width", value)?;
                } else if let Some(value) = arg.strip_prefix("--height=") {
                    config.display_height = parse_u16("height", value)?;
                } else if let Some(value) = arg.strip_prefix("--dc-gpio=") {
                    config.dc_gpio = parse_u64("dc-gpio", value)?;
                } else if let Some(value) = arg.strip_prefix("--display-reset-gpio=") {
                    config.display_reset_gpio = parse_u64("display-reset-gpio", value)?;
                } else if let Some(value) = arg.strip_prefix("--backlight-gpio=") {
                    config.backlight_gpio = parse_u64("backlight-gpio", value)?;
                } else if let Some(value) = arg.strip_prefix("--touch-reset-gpio=") {
                    config.touch_reset_gpio = parse_u64("touch-reset-gpio", value)?;
                } else if let Some(value) = arg.strip_prefix("--touch-int-gpio=") {
                    config.touch_interrupt_gpio = parse_u64("touch-int-gpio", value)?;
                } else {
                    bail!("unknown argument: {arg}\n\n{USAGE}");
                }
            }
        }
    }

    if config.display_width == 0 || config.display_height == 0 {
        bail!("display width and height must be non-zero");
    }

    Ok(config)
}

fn parse_u16(name: &str, value: &str) -> Result<u16> {
    value
        .parse::<u16>()
        .with_context(|| format!("parse --{name} as u16"))
}

fn parse_u32(name: &str, value: &str) -> Result<u32> {
    value
        .parse::<u32>()
        .with_context(|| format!("parse --{name} as u32"))
}

fn parse_u64(name: &str, value: &str) -> Result<u64> {
    value
        .parse::<u64>()
        .with_context(|| format!("parse --{name} as u64"))
}

fn parse_rotation(value: &str) -> Result<Rotation> {
    match value {
        "0" => Ok(Rotation::Deg0),
        "90" => Ok(Rotation::Deg90),
        "180" => Ok(Rotation::Deg180),
        "270" => Ok(Rotation::Deg270),
        _ => bail!("unsupported rotation '{value}', expected 0, 90, 180, or 270"),
    }
}

fn parse_color_order(value: &str) -> Result<ColorOrder> {
    match value {
        "rgb" | "RGB" => Ok(ColorOrder::Rgb),
        "bgr" | "BGR" => Ok(ColorOrder::Bgr),
        _ => bail!("unsupported color order '{value}', expected rgb or bgr"),
    }
}

fn parse_spi_mode(value: &str) -> Result<SpiModeFlags> {
    match value {
        "0" => Ok(SpiModeFlags::SPI_MODE_0),
        "1" => Ok(SpiModeFlags::SPI_MODE_1),
        "2" => Ok(SpiModeFlags::SPI_MODE_2),
        "3" => Ok(SpiModeFlags::SPI_MODE_3),
        _ => bail!("unsupported SPI mode '{value}', expected 0, 1, 2, or 3"),
    }
}

fn init_display(config: &Config) -> Result<DisplayContext> {
    let spi_path = resolve_spi_path(config)?;
    let requested_spi_speed_hz = config.spi_speed_hz;
    let spi_speed_hz = resolve_spi_speed_hz(&spi_path, requested_spi_speed_hz)?;
    log_status(format!(
        "starting display init on {} at {} Hz{}",
        spi_path.display(),
        spi_speed_hz,
        if spi_speed_hz == requested_spi_speed_hz {
            String::new()
        } else {
            format!(" (clamped from requested {requested_spi_speed_hz} Hz to match device tree)")
        }
    ));
    let mut spi = SpidevDevice::open(&spi_path)
        .with_context(|| format!("open SPI device {}", spi_path.display()))?;
    let options = SpidevOptions::new()
        .bits_per_word(8)
        .max_speed_hz(spi_speed_hz)
        .mode(config.spi_mode)
        .build();
    spi.configure(&options)
        .with_context(|| format!("configure SPI device {}", spi_path.display()))?;

    let mut dc = open_output_pin(config.dc_gpio, PinState::High)
        .with_context(|| format!("prepare LCD D/C GPIO {}", config.dc_gpio))?;
    let mut reset = open_output_pin(config.display_reset_gpio, PinState::High)
        .with_context(|| format!("prepare LCD reset GPIO {}", config.display_reset_gpio))?;
    let mut backlight = open_output_pin(config.backlight_gpio, PinState::Low)
        .with_context(|| format!("prepare LCD backlight GPIO {}", config.backlight_gpio))?;
    // spi-gpio owns MISO. Exporting it through sysfs fails with EBUSY.
    // Bring-up uses visible test patterns, not split-CS/dummy-less register reads.
    if config.minimal_display_init {
        log_status("continuing with minimal display initialization");
        reset_display_controller(config.display_reset_gpio, &mut reset)?;
        let display_init_started = Instant::now();
        run_minimal_display_init(
            &spi_path,
            &mut spi,
            &mut dc,
            &mut backlight,
            spi_speed_hz,
            config.spi_mode,
        )?;
        log_status(format!(
            "minimal display initialized on {} at {} Hz in {:?}",
            spi_path.display(),
            spi_speed_hz,
            display_init_started.elapsed()
        ));
        return Ok(DisplayContext {
            driver: None,
            _backlight: backlight,
        });
    }

    log_status("continuing with ST7796 initialization");
    let display_init_started = Instant::now();
    let mut delay = Delay;
    let draw_buffer: &'static mut [u8; DRAW_BUFFER_SIZE] =
        Box::leak(Box::new([0; DRAW_BUFFER_SIZE]));
    let orientation = Orientation::new().flip_horizontal().rotate(config.rotation);
    let interface = SpiInterface::new(spi, dc, draw_buffer);

    let mut display = Builder::new(ST7796, interface)
        .reset_pin(reset)
        .display_size(config.display_width, config.display_height)
        .orientation(orientation)
        .color_order(config.color_order)
        .invert_colors(ColorInversion::Inverted)
        .init(&mut delay)
        .map_err(|error| anyhow!("initialize ST7796 display: {error:?}"))?;

    backlight
        .set_high()
        .with_context(|| format!("enable LCD backlight GPIO {}", config.backlight_gpio))?;

    if config.solid_test {
        run_display_solid_test(&mut display)?;
    }

    log_status(format!(
        "display initialized on {} at {} Hz in {:?}",
        spi_path.display(),
        spi_speed_hz,
        display_init_started.elapsed()
    ));

    Ok(DisplayContext {
        driver: Some(display),
        _backlight: backlight,
    })
}

fn reset_display_controller(pin_num: u64, reset: &mut SysfsPin) -> Result<()> {
    reset
        .set_low()
        .with_context(|| format!("assert LCD reset GPIO {pin_num} low"))?;
    thread::sleep(Duration::from_millis(20));
    reset
        .set_high()
        .with_context(|| format!("release LCD reset GPIO {pin_num}"))?;
    thread::sleep(Duration::from_millis(120));
    Ok(())
}

fn run_minimal_display_init(
    spi_path: &PathBuf,
    spi: &mut SpidevDevice,
    dc: &mut SysfsPin,
    backlight: &mut SysfsPin,
    spi_speed_hz: u32,
    spi_mode: SpiModeFlags,
) -> Result<()> {
    log_status(format!(
        "running minimal display init on {} at {} Hz with SPI mode {}",
        spi_path.display(),
        spi_speed_hz,
        spi_mode_number(spi_mode)
    ));
    write_display_command(spi, dc, &[ST7796_SLPOUT])?;
    thread::sleep(Duration::from_millis(120));
    write_display_command(spi, dc, &[ST7796_DISPON])?;
    thread::sleep(Duration::from_millis(20));
    backlight
        .set_high()
        .context("enable LCD backlight after minimal display init")?;
    log_status("minimal display init complete; mipidsi init and drawing skipped");
    Ok(())
}

fn write_display_command(spi: &mut SpidevDevice, dc: &mut SysfsPin, bytes: &[u8]) -> Result<()> {
    dc.set_low()
        .with_context(|| format!("set LCD D/C low for {} command byte(s)", bytes.len()))?;
    spi.write_all(bytes)
        .with_context(|| format!("write {} display command byte(s)", bytes.len()))?;
    dc.set_high()
        .with_context(|| format!("restore LCD D/C high after {} command byte(s)", bytes.len()))?;
    Ok(())
}

fn spi_mode_number(mode: SpiModeFlags) -> u8 {
    match mode {
        SpiModeFlags::SPI_MODE_0 => 0,
        SpiModeFlags::SPI_MODE_1 => 1,
        SpiModeFlags::SPI_MODE_2 => 2,
        SpiModeFlags::SPI_MODE_3 => 3,
        _ => 255,
    }
}

fn init_touch(config: &Config) -> Result<TouchContext> {
    log_status(format!(
        "starting touch init on {} via {}",
        config.i2c_path.display(),
        config.touch_interrupt_gpio
    ));
    let mut reset = open_output_pin(config.touch_reset_gpio, PinState::High)
        .with_context(|| format!("prepare touch reset GPIO {}", config.touch_reset_gpio))?;
    thread::sleep(Duration::from_millis(5));
    reset
        .set_low()
        .with_context(|| format!("assert touch reset GPIO {} low", config.touch_reset_gpio))?;
    thread::sleep(Duration::from_millis(20));
    reset
        .set_high()
        .with_context(|| format!("release touch reset GPIO {}", config.touch_reset_gpio))?;
    thread::sleep(Duration::from_millis(300));

    let interrupt = open_input_pin(config.touch_interrupt_gpio).with_context(|| {
        format!(
            "prepare touch interrupt GPIO {}",
            config.touch_interrupt_gpio
        )
    })?;
    let i2c = I2cdev::new(&config.i2c_path)
        .with_context(|| format!("open I2C device {}", config.i2c_path.display()))?;
    let mut driver = FT6336U::new(i2c);

    let chip_id = driver
        .read_chip_id()
        .map_err(|error| anyhow!("read FT6336U chip ID: {error:?}"))?;
    let firmware_id = driver
        .read_firmware_id()
        .map_err(|error| anyhow!("read FT6336U firmware ID: {error:?}"))?;

    log_status(format!(
        "touch controller detected on {} (chip_id=0x{chip_id:02x}, firmware_id=0x{firmware_id:02x})",
        config.i2c_path.display()
    ));

    let _ = reset;
    let mut touch = TouchContext {
        driver,
        interrupt,
        events: None,
        previous_mode: None,
    };
    if config.touch_interrupt {
        let previous_mode = touch
            .driver
            .read_g_mode()
            .map_err(|error| anyhow!("read FT6336U interrupt mode: {error:?}"))?;
        touch.previous_mode = Some(match previous_mode {
            0 => GestureMode::Polling,
            1 => GestureMode::Trigger,
            other => bail!("unsupported FT6336U interrupt mode 0x{other:02x}"),
        });
        touch.events = Some(TouchInterrupt::new(config.touch_interrupt_gpio)?);
        touch
            .driver
            .write_g_mode(GestureMode::Trigger)
            .map_err(|error| anyhow!("enable FT6336U interrupt mode: {error:?}"))?;
        let mode = touch
            .driver
            .read_g_mode()
            .map_err(|error| anyhow!("verify FT6336U interrupt mode: {error:?}"))?;
        if mode != 1 {
            bail!("FT6336U did not enter interrupt mode: G_MODE=0x{mode:02x}");
        }
        log_status(format!(
            "touch interrupt mode: G_MODE=0x{mode:02x}, GPIO {}, both edges",
            config.touch_interrupt_gpio
        ));
    }
    Ok(touch)
}

impl Drop for TouchContext {
    fn drop(&mut self) {
        if let Some(mode) = self.previous_mode.take() {
            if let Err(error) = self.driver.write_g_mode(mode) {
                eprintln!("error: restore FT6336U interrupt mode: {error:?}");
            }
        }
    }
}

impl TouchInterrupt {
    fn new(pin_num: u64) -> Result<Self> {
        let pin = Pin::new(pin_num);
        let previous_edge = pin.get_edge().context("read touch GPIO interrupt edge")?;
        let value = File::open(format!("/sys/class/gpio/gpio{pin_num}/value"))
            .context("open touch GPIO event source")?;
        let mut events = Self { value, pin, previous_edge };
        events
            .pin
            .set_edge(Edge::BothEdges)
            .context("enable touch GPIO interrupts")?;
        // Clear only the setup notification. Never clear again before waiting:
        // events arriving during I2C reads or SPI drawing must remain pending.
        events.acknowledge()?;
        Ok(events)
    }

    fn acknowledge(&mut self) -> Result<()> {
        self.value.rewind().context("rewind touch GPIO event source")?;
        let mut value = [0_u8; 1];
        self.value.read_exact(&mut value).context("acknowledge touch GPIO event")?;
        Ok(())
    }

    fn wait(&mut self, timeout: Option<Duration>) -> Result<bool> {
        if !wait_for_event(&self.value, PollFlags::POLLPRI | PollFlags::POLLERR, timeout)? {
            return Ok(false);
        }
        self.acknowledge()?;
        Ok(true)
    }
}

impl Drop for TouchInterrupt {
    fn drop(&mut self) {
        if let Err(error) = self.pin.set_edge(self.previous_edge) {
            eprintln!("error: restore touch GPIO interrupt edge: {error}");
        }
    }
}

fn irq_poll_timeout(timeout: Option<Duration>) -> i32 {
    match timeout {
        None => -1,
        Some(duration) => duration
            .as_nanos()
            .div_ceil(1_000_000)
            .min(i32::MAX as u128) as i32,
    }
}

fn wait_for_event<F: AsFd>(
    source: &F,
    interests: PollFlags,
    timeout: Option<Duration>,
) -> Result<bool> {
    let started = Instant::now();
    loop {
        let remaining = timeout.map(|duration| duration.saturating_sub(started.elapsed()));
        if remaining == Some(Duration::ZERO) {
            return Ok(false);
        }
        let mut descriptors = [PollFd::new(source, interests)];
        match poll(&mut descriptors, irq_poll_timeout(remaining)) {
            Ok(0) => return Ok(false),
            Ok(_) => {
                let ready = descriptors[0].revents().context("unknown touch GPIO event flags")?;
                if ready.intersects(PollFlags::POLLHUP | PollFlags::POLLNVAL) {
                    bail!("touch GPIO event source closed or invalid");
                }
                return Ok(true);
            }
            Err(Errno::EINTR) => continue,
            Err(error) => return Err(error).context("wait for touch GPIO event"),
        }
    }
}

fn resolve_spi_path(config: &Config) -> Result<PathBuf> {
    if let Some(path) = &config.spi_path {
        return Ok(path.clone());
    }

    let mut candidates = Vec::new();
    for entry in fs::read_dir("/dev").context("scan /dev for spidev nodes")? {
        let entry = entry.context("read /dev entry")?;
        let name = entry.file_name();
        if name.to_string_lossy().starts_with("spidev") {
            candidates.push(entry.path());
        }
    }
    candidates.sort();

    match candidates.len() {
        0 => bail!(
            "no /dev/spidev* device found; ensure the SPI overlay is loaded or pass --spi=/dev/spidevX.Y"
        ),
        1 => Ok(candidates.remove(0)),
        _ => {
            let joined = candidates
                .iter()
                .map(|path| path.display().to_string())
                .collect::<Vec<_>>()
                .join(", ");
            bail!("multiple SPI devices found ({joined}); pass --spi=/dev/spidevX.Y to choose one")
        }
    }
}

fn resolve_spi_speed_hz(spi_path: &PathBuf, requested_hz: u32) -> Result<u32> {
    let Some(spi_device_id) = parse_spi_device_id(spi_path) else {
        return Ok(requested_hz);
    };

    let Some(dt_max_hz) = read_device_tree_spi_max_frequency(&spi_device_id)? else {
        return Ok(requested_hz);
    };

    Ok(requested_hz.min(dt_max_hz))
}

fn parse_spi_device_id(spi_path: &PathBuf) -> Option<String> {
    let name = spi_path.file_name()?.to_str()?;
    let suffix = name.strip_prefix("spidev")?;
    let (bus, chip_select) = suffix.split_once('.')?;
    if bus.is_empty()
        || chip_select.is_empty()
        || !bus.chars().all(|ch| ch.is_ascii_digit())
        || !chip_select.chars().all(|ch| ch.is_ascii_digit())
    {
        return None;
    }
    Some(format!("spi{bus}.{chip_select}"))
}

fn read_device_tree_spi_max_frequency(spi_device_id: &str) -> Result<Option<u32>> {
    for property_path in candidate_spi_max_frequency_paths(spi_device_id) {
        if !property_path.exists() {
            continue;
        }

        let data = fs::read(&property_path)
            .with_context(|| format!("read {}", property_path.display()))?;
        let value = decode_device_tree_u32(&data).with_context(|| {
            format!(
                "decode device tree SPI max frequency from {}",
                property_path.display()
            )
        })?;
        return Ok(Some(value));
    }

    Ok(None)
}

fn candidate_spi_max_frequency_paths(spi_device_id: &str) -> [PathBuf; 3] {
    [
        PathBuf::from(format!(
            "/sys/bus/spi/devices/{spi_device_id}/of_node/spi-max-frequency"
        )),
        PathBuf::from(format!(
            "/sys/class/spidev/{}\
/device/of_node/spi-max-frequency",
            spi_device_id.replacen("spi", "spidev", 1)
        )),
        PathBuf::from(format!(
            "/proc/device-tree/ocp/spi_gpio/{spi_device_id}/spi-max-frequency"
        )),
    ]
}

fn decode_device_tree_u32(bytes: &[u8]) -> Result<u32> {
    let bytes: [u8; 4] = bytes
        .try_into()
        .map_err(|_| anyhow!("expected 4 bytes, got {}", bytes.len()))?;
    Ok(u32::from_be_bytes(bytes))
}

fn open_output_pin(pin_num: u64, initial_state: PinState) -> Result<SysfsPin> {
    let gpio_path = export_gpio(pin_num)?;
    fs::write(gpio_path.join("direction"), "out")
        .with_context(|| format!("set GPIO {pin_num} direction to out"))?;
    thread::sleep(Duration::from_millis(10));
    fs::write(
        gpio_path.join("value"),
        match initial_state {
            PinState::Low => "0",
            PinState::High => "1",
        },
    )
    .with_context(|| format!("set GPIO {pin_num} initial value"))?;
    Ok(SysfsPin::new(pin_num))
}

fn open_input_pin(pin_num: u64) -> Result<SysfsPin> {
    let gpio_path = export_gpio(pin_num)?;
    fs::write(gpio_path.join("direction"), "in")
        .with_context(|| format!("set GPIO {pin_num} direction to in"))?;
    Ok(SysfsPin::new(pin_num))
}

fn export_gpio(pin_num: u64) -> Result<PathBuf> {
    let gpio_path = PathBuf::from(format!("/sys/class/gpio/gpio{pin_num}"));
    if !gpio_path.exists() {
        match fs::write("/sys/class/gpio/export", format!("{pin_num}")) {
            Ok(()) => {}
            Err(_error) if gpio_path.exists() => {}
            Err(error) => return Err(error).with_context(|| format!("export GPIO {pin_num}")),
        }
    }
    wait_for_gpio_node(pin_num, "direction")?;
    wait_for_gpio_node(pin_num, "value")?;
    Ok(gpio_path)
}

fn wait_for_gpio_node(pin_num: u64, node: &str) -> Result<()> {
    let path = format!("/sys/class/gpio/gpio{pin_num}/{node}");
    let started = Instant::now();
    while !PathBuf::from(&path).exists() {
        if started.elapsed() >= Duration::from_secs(1) {
            bail!("timed out waiting for {path}");
        }
        thread::sleep(Duration::from_millis(10));
    }
    Ok(())
}

fn run_display_solid_test(display: &mut DisplayDriver) -> Result<()> {
    let sequence = [
        (Rgb565::RED, "solid red"),
        (Rgb565::GREEN, "solid green"),
        (Rgb565::BLUE, "solid blue"),
        (Rgb565::WHITE, "solid white"),
        (Rgb565::BLACK, "solid black"),
    ];

    for (color, label) in sequence {
        log_status(format!("display solid test: {label}"));
        display
            .clear(color)
            .map_err(|error| anyhow!("clear display: {error:?}"))?;
        thread::sleep(Duration::from_millis(500));
    }

    Ok(())
}

fn run_display_only(config: &Config, display: &mut DisplayContext) -> Result<()> {
    if let Some(driver) = display.driver.as_mut() {
        draw_idle_screen(driver, config, "SPI display ready")?;
        log_status("LCD corners: top-left red, top-right blue, bottom-left green, bottom-right white");
    } else {
        log_status("display-only mode in minimal display init path; no drawing available");
    }
    wait_until_done(config.duration);
    Ok(())
}

fn run_touch_loop(
    config: &Config,
    mut display: Option<&mut DisplayContext>,
    touch: &mut TouchContext,
) -> Result<()> {
    if let Some(driver) = display.as_deref_mut().and_then(|ctx| ctx.driver.as_mut()) {
        draw_idle_screen(driver, config, "Touch test: drag one or two fingers")?;
    }
    let start = Instant::now();
    let mut last_snapshot: Option<TouchSnapshot> = None;
    let mut redraws = 0_u64;
    let mut total_redraw_time = Duration::ZERO;
    let mut max_redraw_time = Duration::ZERO;
    let mut gpio_events = 0_u64;
    let mut report_reads = 0_u64;

    loop {
        let remaining = config.duration.map(|duration| duration.saturating_sub(start.elapsed()));
        if remaining == Some(Duration::ZERO) {
            break;
        }

        if report_reads > 0 {
            if let Some(events) = touch.events.as_mut() {
                if !events.wait(remaining)? {
                    continue;
                }
                gpio_events += 1;
            } else {
                thread::sleep(
                    remaining.map_or(config.poll_interval, |time| time.min(config.poll_interval)),
                );
            }
            if config.duration.is_some_and(|duration| start.elapsed() >= duration) {
                break;
            }
        }

        // One startup read handles a contact already present before waiting.
        // Every subsequent interrupt-mode read requires a GPIO notification.
        let snapshot = read_touch_snapshot(touch, config)?;
        report_reads += 1;
        if last_snapshot.as_ref() != Some(&snapshot) {
            log_touch_snapshot(&snapshot);
            let positions_changed = last_snapshot
                .as_ref()
                .is_none_or(|previous| previous.points != snapshot.points);
            if positions_changed && snapshot.points.iter().flatten().any(|point| point.mapped.is_some()) {
                if let Some(driver) = display.as_deref_mut().and_then(|ctx| ctx.driver.as_mut()) {
                    let redraw_started = Instant::now();
                    draw_touch_snapshot(driver, &snapshot)?;
                    let elapsed = redraw_started.elapsed();
                    redraws += 1;
                    total_redraw_time += elapsed;
                    max_redraw_time = max_redraw_time.max(elapsed);
                }
            }
            last_snapshot = Some(snapshot);
        }
    }

    if config.touch_interrupt {
        log_status(format!(
            "touch IRQ summary: gpio_events={gpio_events}, report_reads={report_reads}, startup_reads={}",
            u8::from(report_reads > 0)
        ));
    }
    if redraws > 0 {
        log_status(format!(
            "touch marker drawing: {redraws} updates, average {:.2} ms, max {:.2} ms",
            total_redraw_time.as_secs_f64() * 1000.0 / redraws as f64,
            max_redraw_time.as_secs_f64() * 1000.0,
        ));
    }
    if let Some(driver) = display.as_deref_mut().and_then(|ctx| ctx.driver.as_mut()) {
        draw_header(driver, config, "Touch test complete.")?;
    }

    Ok(())
}

fn read_touch_snapshot(touch: &mut TouchContext, config: &Config) -> Result<TouchSnapshot> {
    let data = touch
        .driver
        .scan()
        .map_err(|error| anyhow!("poll FT6336U touch data: {error:?}"))?;
    let interrupt_low = touch
        .interrupt
        .is_low()
        .context("read touch interrupt GPIO")?;

    Ok(map_touch_data(config, data, interrupt_low))
}

fn map_touch_data(config: &Config, data: TouchData, interrupt_low: bool) -> TouchSnapshot {
    let count = usize::from(data.touch_count.min(2));
    let mut points = [None, None];
    for (index, point) in data
        .points
        .iter()
        .filter(|point| point.status != TouchStatus::Release)
        .take(count)
        .enumerate()
    {
        points[index] = Some(ReportedTouch {
            raw_x: point.x,
            raw_y: point.y,
            mapped: map_touch_point(config, *point),
        });
    }

    TouchSnapshot {
        touch_count: data.touch_count,
        interrupt_low,
        points,
    }
}

fn map_touch_point(config: &Config, point: TouchPoint) -> Option<Point> {
    let mut x = i32::from(point.x);
    let mut y = i32::from(point.y);

    if config.touch_swap_xy {
        std::mem::swap(&mut x, &mut y);
    }
    if config.touch_invert_x {
        x = i32::from(config.display_width) - 1 - x;
    }
    if config.touch_invert_y {
        y = i32::from(config.display_height) - 1 - y;
    }

    if x < 0
        || y < 0
        || x >= i32::from(config.display_width)
        || y >= i32::from(config.display_height)
    {
        return None;
    }

    Some(Point::new(x, y))
}

fn log_touch_snapshot(snapshot: &TouchSnapshot) {
    let mut line = String::new();
    let _ = write!(
        &mut line,
        "touch_count={} int_low={}",
        snapshot.touch_count, snapshot.interrupt_low
    );

    for (index, point) in snapshot.points.iter().enumerate() {
        if let Some(point) = point {
            let _ = write!(
                &mut line,
                " p{}=raw({}, {})",
                index, point.raw_x, point.raw_y
            );
            if let Some(mapped) = point.mapped {
                let _ = write!(&mut line, " mapped({}, {})", mapped.x, mapped.y);
            } else {
                let _ = write!(&mut line, " mapped(out-of-range)");
            }
        }
    }

    println!("{line}");
}

fn draw_idle_screen(display: &mut DisplayDriver, config: &Config, message: &str) -> Result<()> {
    display
        .clear(Rgb565::BLACK)
        .map_err(|error| anyhow!("clear display: {error:?}"))?;
    draw_header(display, config, message)?;
    draw_centered_text(
        display,
        config,
        if config.skip_touch {
            "ST7796 SPI display"
        } else {
            "Touch the panel to leave trails."
        },
        Rgb565::WHITE,
        Rgb565::BLACK,
    )?;

    if config.skip_touch {
        let width = u32::from(config.display_width);
        let height = u32::from(config.display_height);
        let diameter = 32_u32.min(width / 4).min(height / 4).max(1);
        let margin = 8_u32.min((width - diameter) / 2).min((height - diameter) / 2);
        let left = margin as i32;
        let top = margin as i32;
        let right = (width - margin - diameter) as i32;
        let bottom = (height - margin - diameter) as i32;
        let corners = [
            (Point::new(left, top), Rgb565::RED),
            (Point::new(right, top), Rgb565::BLUE),
            (Point::new(left, bottom), Rgb565::GREEN),
            (Point::new(right, bottom), Rgb565::WHITE),
        ];
        for (position, color) in corners {
            Circle::new(position, diameter)
                .into_styled(PrimitiveStyle::with_fill(color))
                .draw(display)
                .map_err(|error| anyhow!("draw corner circle: {error:?}"))?;
        }
    }
    Ok(())
}

fn draw_touch_snapshot(display: &mut DisplayDriver, snapshot: &TouchSnapshot) -> Result<()> {
    for point in snapshot.points.iter().flatten() {
        if let Some(mapped) = point.mapped {
            // One address window per marker instead of a circle's scanline windows.
            display
                .fill_solid(
                    &Rectangle::new(mapped - Point::new(5, 5), Size::new(10, 10)),
                    Rgb565::GREEN,
                )
                .map_err(|error| anyhow!("draw touch marker: {error:?}"))?;
        }
    }

    Ok(())
}

fn draw_header(display: &mut DisplayDriver, config: &Config, message: &str) -> Result<()> {
    Rectangle::new(
        Point::zero(),
        Size::new(u32::from(config.display_width), 28),
    )
    .into_styled(PrimitiveStyle::with_fill(Rgb565::BLACK))
    .draw(display)
    .map_err(|error| anyhow!("draw header background: {error:?}"))?;

    let style = MonoTextStyleBuilder::new()
        .font(&FONT_6X10)
        .text_color(Rgb565::WHITE)
        .background_color(Rgb565::BLACK)
        .build();
    Text::with_alignment(
        message,
        Point::new(i32::from(config.display_width) / 2, 18),
        style,
        Alignment::Center,
    )
    .draw(display)
    .map_err(|error| anyhow!("draw header text: {error:?}"))?;

    Ok(())
}

fn draw_centered_text(
    display: &mut DisplayDriver,
    config: &Config,
    text: &str,
    text_color: Rgb565,
    background_color: Rgb565,
) -> Result<()> {
    let style = MonoTextStyleBuilder::new()
        .font(&FONT_6X10)
        .text_color(text_color)
        .background_color(background_color)
        .build();
    Text::with_alignment(
        text,
        Point::new(
            i32::from(config.display_width) / 2,
            i32::from(config.display_height) / 2,
        ),
        style,
        Alignment::Center,
    )
    .draw(display)
    .map_err(|error| anyhow!("draw centered text: {error:?}"))?;
    Ok(())
}

fn wait_until_done(duration: Option<Duration>) {
    if let Some(duration) = duration {
        thread::sleep(duration);
    } else {
        loop {
            thread::sleep(Duration::from_secs(1));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn config() -> Config {
        Config::default()
    }

    #[test]
    fn rounds_irq_timeouts_without_busy_waits() {
        assert_eq!(irq_poll_timeout(None), -1);
        assert_eq!(irq_poll_timeout(Some(Duration::ZERO)), 0);
        assert_eq!(irq_poll_timeout(Some(Duration::from_nanos(1))), 1);
        assert_eq!(irq_poll_timeout(Some(Duration::from_millis(1))), 1);
        assert_eq!(irq_poll_timeout(Some(Duration::from_micros(1001))), 2);
        assert_eq!(
            irq_poll_timeout(Some(Duration::from_millis(i32::MAX as u64))),
            i32::MAX
        );
        assert_eq!(irq_poll_timeout(Some(Duration::MAX)), i32::MAX);
    }

    #[test]
    fn interrupt_wait_preserves_events_queued_during_rendering() {
        use std::os::unix::net::UnixStream;

        let (mut source, mut producer) = UnixStream::pair().unwrap();
        let timeout = Some(Duration::from_millis(100));
        producer.write_all(b"a").unwrap();
        assert!(wait_for_event(&source, PollFlags::POLLIN, timeout).unwrap());
        let mut byte = [0];
        source.read_exact(&mut byte).unwrap();

        // A new notification arrives while the caller is doing other work.
        producer.write_all(b"b").unwrap();
        assert!(wait_for_event(&source, PollFlags::POLLIN, timeout).unwrap());
    }

    #[test]
    fn interrupt_wait_stops_when_idle_deadline_expires() {
        use std::os::unix::net::UnixStream;

        let (source, _producer) = UnixStream::pair().unwrap();
        let timeout = Duration::from_millis(5);
        let started = Instant::now();
        assert!(!wait_for_event(&source, PollFlags::POLLIN, Some(timeout)).unwrap());
        assert!(started.elapsed() >= timeout);
    }

    #[test]
    fn interrupt_wait_reports_closed_event_source() {
        use std::os::unix::net::UnixStream;

        let (source, producer) = UnixStream::pair().unwrap();
        drop(producer);
        let error = wait_for_event(
            &source,
            PollFlags::POLLIN,
            Some(Duration::from_millis(100)),
        ).unwrap_err();
        assert!(error.to_string().contains("closed or invalid"));
    }

    #[test]
    fn tracks_remaining_contact_after_first_contact_lifts() {
        let cfg = config();
        let mut data = TouchData {
            touch_count: 2,
            points: [
                TouchPoint { status: TouchStatus::Touch, x: 10, y: 20 },
                TouchPoint { status: TouchStatus::Stream, x: 210, y: 310 },
            ],
        };
        assert_eq!(
            map_touch_data(&cfg, data, false).points,
            [
                Some(ReportedTouch { raw_x: 10, raw_y: 20, mapped: Some(Point::new(10, 20)) }),
                Some(ReportedTouch { raw_x: 210, raw_y: 310, mapped: Some(Point::new(210, 310)) }),
            ]
        );

        data.touch_count = 1;
        data.points[0].status = TouchStatus::Release;
        data.points[1].x = 240;
        data.points[1].y = 330;
        assert_eq!(
            map_touch_data(&cfg, data, false).points,
            [
                Some(ReportedTouch { raw_x: 240, raw_y: 330, mapped: Some(Point::new(240, 330)) }),
                None,
            ]
        );

        data.touch_count = 0;
        data.points[1].status = TouchStatus::Release;
        assert_eq!(map_touch_data(&cfg, data, false).points, [None, None]);
    }

    #[test]
    fn maps_touch_without_transform() {
        let cfg = config();
        let mapped = map_touch_point(
            &cfg,
            TouchPoint {
                status: TouchStatus::Touch,
                x: 12,
                y: 34,
            },
        );
        assert_eq!(mapped, Some(Point::new(12, 34)));
    }

    #[test]
    fn maps_touch_with_swap_and_invert() {
        let mut cfg = config();
        cfg.display_width = 320;
        cfg.display_height = 480;
        cfg.touch_swap_xy = true;
        cfg.touch_invert_x = true;
        cfg.touch_invert_y = true;

        let mapped = map_touch_point(
            &cfg,
            TouchPoint {
                status: TouchStatus::Touch,
                x: 10,
                y: 20,
            },
        );

        assert_eq!(mapped, Some(Point::new(299, 469)));
    }

    #[test]
    fn rejects_out_of_range_touch() {
        let cfg = config();
        let mapped = map_touch_point(
            &cfg,
            TouchPoint {
                status: TouchStatus::Touch,
                x: 999,
                y: 999,
            },
        );
        assert_eq!(mapped, None);
    }

    #[test]
    fn parses_spi_device_id_from_spidev_path() {
        assert_eq!(
            parse_spi_device_id(&PathBuf::from("/dev/spidev0.1")),
            Some(String::from("spi0.1"))
        );
    }

    #[test]
    fn rejects_unexpected_spi_device_path() {
        assert_eq!(parse_spi_device_id(&PathBuf::from("/dev/not-spi0.1")), None);
        assert_eq!(parse_spi_device_id(&PathBuf::from("/dev/spidev0")), None);
    }

    #[test]
    fn decodes_big_endian_device_tree_u32() {
        assert_eq!(
            decode_device_tree_u32(&[0x00, 0x0f, 0x42, 0x40]).unwrap(),
            1_000_000
        );
    }

    #[test]
    fn rejects_invalid_device_tree_u32_length() {
        let error = decode_device_tree_u32(&[0x00, 0x01, 0x02]).unwrap_err();
        assert!(error.to_string().contains("expected 4 bytes"));
    }

    #[test]
    fn parses_spi_mode_argument() {
        let cfg = parse_args([
            String::from("display_touch_tester"),
            String::from("--spi-mode=3"),
        ])
        .unwrap();
        assert_eq!(cfg.spi_mode, SpiModeFlags::SPI_MODE_3);
    }

    #[test]
    fn parses_solid_and_minimal_flags() {
        let cfg = parse_args([
            String::from("display_touch_tester"),
            String::from("--solid-test"),
            String::from("--minimal-display-init"),
        ])
        .unwrap();
        assert!(cfg.solid_test);
        assert!(cfg.minimal_display_init);
    }
}
