use std::env;
use std::fmt::Write as _;
use std::io::{self, Write as _};
use std::path::PathBuf;
use std::process;
use std::thread;
use std::time::{Duration, Instant};

use anyhow::{anyhow, bail, Context, Result};
use display_touch_tester::display::{ColorOrder, Rotation};
use display_touch_tester::touch::TouchSnapshot;
use embedded_graphics::mono_font::ascii::FONT_6X10;
use embedded_graphics::mono_font::MonoTextStyleBuilder;
use embedded_graphics::pixelcolor::Rgb565;
use embedded_graphics::prelude::*;
use embedded_graphics::primitives::{Circle, PrimitiveStyle, Rectangle};
use embedded_graphics::text::{Alignment, Text};
use spidev::SpiModeFlags;

mod linux;

use linux::display::{init_display, DisplayContext, DisplayDriver};
use linux::touch::{init_touch, read_touch_snapshot, TouchContext};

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
            let mut draw_buffer = [0_u8; DRAW_BUFFER_SIZE];
            let mut display = init_display(&config, &mut draw_buffer)?;
            let mut touch = init_touch(&config)?;
            run_touch_loop(&config, Some(&mut display), &mut touch)?;
        }
        (false, true) => {
            let mut draw_buffer = [0_u8; DRAW_BUFFER_SIZE];
            let mut display = init_display(&config, &mut draw_buffer)?;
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

fn run_display_only(config: &Config, display: &mut DisplayContext<'_>) -> Result<()> {
    if let Some(driver) = display.driver.as_mut() {
        draw_idle_screen(driver, config, "SPI display ready")?;
        log_status(
            "LCD corners: top-left red, top-right blue, bottom-left green, bottom-right white",
        );
    } else {
        log_status("display-only mode in minimal display init path; no drawing available");
    }
    wait_until_done(config.duration);
    Ok(())
}

fn run_touch_loop(
    config: &Config,
    mut display: Option<&mut DisplayContext<'_>>,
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
        let remaining = config
            .duration
            .map(|duration| duration.saturating_sub(start.elapsed()));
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
            if config
                .duration
                .is_some_and(|duration| start.elapsed() >= duration)
            {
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
            if positions_changed
                && snapshot
                    .points
                    .iter()
                    .flatten()
                    .any(|point| point.mapped.is_some())
            {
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

fn draw_idle_screen(display: &mut DisplayDriver<'_>, config: &Config, message: &str) -> Result<()> {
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
        let margin = 8_u32
            .min((width - diameter) / 2)
            .min((height - diameter) / 2);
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

fn draw_touch_snapshot(display: &mut DisplayDriver<'_>, snapshot: &TouchSnapshot) -> Result<()> {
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

fn draw_header(display: &mut DisplayDriver<'_>, config: &Config, message: &str) -> Result<()> {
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
    display: &mut DisplayDriver<'_>,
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
