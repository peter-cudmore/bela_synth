use std::fs;
use std::io::Write as _;
use std::path::PathBuf;
use std::thread;
use std::time::{Duration, Instant};

use anyhow::{anyhow, bail, Context, Result};
use display_touch_tester::display::{self, interface::SpiInterface};
use embedded_graphics::pixelcolor::Rgb565;
use embedded_graphics::prelude::*;
use embedded_hal::digital::{OutputPin as _, PinState};
use linux_embedded_hal::{Delay, SpidevDevice, SysfsPin};
use spidev::{SpiModeFlags, SpidevOptions};

use super::open_output_pin;
use crate::{log_status, Config};

const ST7796_SLPOUT: u8 = 0x11;
const ST7796_DISPON: u8 = 0x29;

pub(crate) type DisplayDriver<'a> =
    display::Driver<SpiInterface<'a, SpidevDevice, SysfsPin>, SysfsPin>;

pub(crate) struct DisplayContext<'a> {
    pub(crate) driver: Option<DisplayDriver<'a>>,
    _backlight: SysfsPin,
}

pub(crate) fn init_display<'a>(
    config: &Config,
    draw_buffer: &'a mut [u8],
) -> Result<DisplayContext<'a>> {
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
    let interface = SpiInterface::new(spi, dc, draw_buffer);
    let panel = display::Config {
        width: config.display_width,
        height: config.display_height,
        rotation: config.rotation,
        color_order: config.color_order,
    };
    let mut display = display::init(interface, reset, &panel, &mut delay)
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

fn run_display_solid_test(display: &mut DisplayDriver<'_>) -> Result<()> {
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

#[cfg(test)]
mod tests {
    use super::*;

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
}
