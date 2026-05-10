use std::env;
use std::fmt::Write as _;
use std::fs;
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
use ft6336u_driver::{TouchPoint, FT6336U};
use linux_embedded_hal::{Delay, I2cdev, SpidevDevice, SysfsPin};
use mipidsi::interface::SpiInterface;
use mipidsi::models::ST7796;
use mipidsi::options::{ColorOrder, Orientation, Rotation};
use mipidsi::{Builder, Display};
use spidev::{SpiModeFlags, SpidevOptions};

const DEFAULT_WIDTH: u16 = 320;
const DEFAULT_HEIGHT: u16 = 480;
const DEFAULT_DURATION_SECONDS: u64 = 30;
const DEFAULT_POLL_MS: u64 = 50;
const DEFAULT_SPI_SPEED_HZ: u32 = 16_000_000;
const DEFAULT_SPI_MODE: SpiModeFlags = SpiModeFlags::SPI_MODE_0;
const DEFAULT_TOUCH_I2C: &str = "/dev/i2c-1";
const DEFAULT_DISPLAY_DC_GPIO: u64 = 22;
const DEFAULT_DISPLAY_RESET_GPIO: u64 = 78;
const DEFAULT_DISPLAY_BACKLIGHT_GPIO: u64 = 23;
const DEFAULT_TOUCH_RESET_GPIO: u64 = 49;
const DEFAULT_TOUCH_INTERRUPT_GPIO: u64 = 5;
const DRAW_BUFFER_SIZE: usize = 512;

const USAGE: &str = "display_touch_tester

Usage:
  display_touch_tester [--spi=/dev/spidevX.Y] [--i2c=/dev/i2c-1] [options]

Options:
  --spi=PATH                  SPI device for the display. If omitted, auto-detects a single /dev/spidev* node.
  --i2c=PATH                  I2C device for the touch controller. Default: /dev/i2c-1.
  --duration-seconds=N        Run time before exit. Use 0 to run until interrupted. Default: 30.
  --poll-ms=N                 Touch polling interval in milliseconds. Default: 50.
  --speed-hz=N                SPI clock for the display. Default: 16000000.
  --rotation=0|90|180|270     Display rotation. Default: 0.
  --color-order=rgb|bgr       Display color order. Default: bgr.
  --width=N                   Logical display width. Default: 320.
  --height=N                  Logical display height. Default: 480.
  --dc-gpio=N                 LCD D/C GPIO number. Default: 22.
  --display-reset-gpio=N      LCD reset GPIO number. Default: 78.
  --backlight-gpio=N          LCD backlight GPIO number. Default: 23.
  --touch-reset-gpio=N        Touch reset GPIO number. Default: 49.
  --touch-int-gpio=N          Touch interrupt GPIO number. Default: 5.
  --touch-swap-xy             Swap touch X/Y before mapping.
  --touch-invert-x            Mirror touch X across the display width.
  --touch-invert-y            Mirror touch Y across the display height.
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
    spi_speed_hz: u32,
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
            spi_speed_hz: DEFAULT_SPI_SPEED_HZ,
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
            skip_display: false,
            skip_touch: false,
        }
    }
}

struct DisplayContext {
    driver: DisplayDriver,
    _backlight: SysfsPin,
}

struct TouchContext {
    driver: FT6336U<I2cdev>,
    interrupt: SysfsPin,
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
        println!("nothing to do: both display and touch tests are disabled");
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

fn parse_args(args: impl IntoIterator<Item = String>) -> Result<Config> {
    let mut config = Config::default();

    for arg in args.into_iter().skip(1) {
        match arg.as_str() {
            "--help" | "-h" => {
                print!("{USAGE}");
                process::exit(0);
            }
            "--touch-swap-xy" => config.touch_swap_xy = true,
            "--touch-invert-x" => config.touch_invert_x = true,
            "--touch-invert-y" => config.touch_invert_y = true,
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

fn init_display(config: &Config) -> Result<DisplayContext> {
    let spi_path = resolve_spi_path(config)?;
    let mut spi = SpidevDevice::open(&spi_path)
        .with_context(|| format!("open SPI device {}", spi_path.display()))?;
    let options = SpidevOptions::new()
        .bits_per_word(8)
        .max_speed_hz(config.spi_speed_hz)
        .mode(DEFAULT_SPI_MODE)
        .build();
    spi.configure(&options)
        .with_context(|| format!("configure SPI device {}", spi_path.display()))?;

    let dc = open_output_pin(config.dc_gpio, PinState::Low)
        .with_context(|| format!("prepare LCD D/C GPIO {}", config.dc_gpio))?;
    let reset = open_output_pin(config.display_reset_gpio, PinState::High)
        .with_context(|| format!("prepare LCD reset GPIO {}", config.display_reset_gpio))?;
    let mut backlight = open_output_pin(config.backlight_gpio, PinState::Low)
        .with_context(|| format!("prepare LCD backlight GPIO {}", config.backlight_gpio))?;

    let mut delay = Delay;
    let draw_buffer: &'static mut [u8; DRAW_BUFFER_SIZE] =
        Box::leak(Box::new([0; DRAW_BUFFER_SIZE]));
    let orientation = Orientation::new().rotate(config.rotation);
    let interface = SpiInterface::new(spi, dc, draw_buffer);

    let mut display = Builder::new(ST7796, interface)
        .reset_pin(reset)
        .display_size(config.display_width, config.display_height)
        .orientation(orientation)
        .color_order(config.color_order)
        .init(&mut delay)
        .map_err(|error| anyhow!("initialize ST7796 display: {error:?}"))?;

    backlight
        .set_high()
        .with_context(|| format!("enable LCD backlight GPIO {}", config.backlight_gpio))?;

    run_display_smoke_test(&mut display)?;
    draw_idle_screen(&mut display, config, "Display ready. Waiting for touch...")?;

    println!(
        "display initialized on {} at {} Hz",
        spi_path.display(),
        config.spi_speed_hz
    );

    Ok(DisplayContext {
        driver: display,
        _backlight: backlight,
    })
}

fn init_touch(config: &Config) -> Result<TouchContext> {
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
    thread::sleep(Duration::from_millis(200));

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

    println!(
        "touch controller detected on {} (chip_id=0x{chip_id:02x}, firmware_id=0x{firmware_id:02x})",
        config.i2c_path.display()
    );

    let _ = reset;
    Ok(TouchContext { driver, interrupt })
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
            Err(error) if gpio_path.exists() => {}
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

fn run_display_smoke_test(display: &mut DisplayDriver) -> Result<()> {
    let sequence = [
        (Rgb565::RED, "red"),
        (Rgb565::GREEN, "green"),
        (Rgb565::BLUE, "blue"),
        (Rgb565::WHITE, "white"),
        (Rgb565::BLACK, "black"),
    ];

    for (color, label) in sequence {
        display
            .clear(color)
            .map_err(|error| anyhow!("clear display: {error:?}"))?;
        draw_centered_text(display, label, Rgb565::BLACK, color)?;
        thread::sleep(Duration::from_millis(250));
    }

    Ok(())
}

fn run_display_only(config: &Config, display: &mut DisplayContext) -> Result<()> {
    draw_idle_screen(
        &mut display.driver,
        config,
        "Display-only mode. Use --skip-touch to keep this screen up.",
    )?;
    wait_until_done(config.duration);
    Ok(())
}

fn run_touch_loop(
    config: &Config,
    mut display: Option<&mut DisplayContext>,
    touch: &mut TouchContext,
) -> Result<()> {
    let start = Instant::now();
    let mut last_snapshot: Option<TouchSnapshot> = None;

    loop {
        if let Some(duration) = config.duration {
            if start.elapsed() >= duration {
                break;
            }
        }

        let snapshot = read_touch_snapshot(touch, config)?;
        if last_snapshot.as_ref() != Some(&snapshot) {
            log_touch_snapshot(&snapshot);
            if let Some(display_ctx) = display.as_deref_mut() {
                draw_touch_snapshot(&mut display_ctx.driver, config, &snapshot)?;
            }
            last_snapshot = Some(snapshot);
        }

        thread::sleep(config.poll_interval);
    }

    if let Some(display_ctx) = display.as_deref_mut() {
        draw_idle_screen(&mut display_ctx.driver, config, "Touch test complete.")?;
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

    let count = usize::from(data.touch_count.min(2));
    let mut points = [None, None];
    for (index, point) in data.points.iter().take(count).enumerate() {
        points[index] = Some(ReportedTouch {
            raw_x: point.x,
            raw_y: point.y,
            mapped: map_touch_point(config, *point),
        });
    }

    Ok(TouchSnapshot {
        touch_count: data.touch_count,
        interrupt_low,
        points,
    })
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
        "Touch the panel to leave trails.",
        Rgb565::WHITE,
        Rgb565::BLACK,
    )?;
    Ok(())
}

fn draw_touch_snapshot(
    display: &mut DisplayDriver,
    config: &Config,
    snapshot: &TouchSnapshot,
) -> Result<()> {
    let message = if snapshot.touch_count == 0 {
        "No touch detected"
    } else {
        "Touch detected"
    };
    draw_header(display, config, message)?;

    for point in snapshot.points.iter().flatten() {
        if let Some(mapped) = point.mapped {
            Circle::new(mapped - Point::new(6, 6), 12)
                .into_styled(PrimitiveStyle::with_fill(Rgb565::GREEN))
                .draw(display)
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
        Point::new(i32::from(DEFAULT_WIDTH) / 2, i32::from(DEFAULT_HEIGHT) / 2),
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
    use ft6336u_driver::TouchStatus;

    fn config() -> Config {
        Config::default()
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
}
