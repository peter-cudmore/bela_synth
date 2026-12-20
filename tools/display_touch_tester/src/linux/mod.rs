//! Linux-only device and GPIO adapters for the tester binary.

use std::fs;
use std::path::PathBuf;
use std::thread;
use std::time::{Duration, Instant};

use anyhow::{bail, Context, Result};
use embedded_hal::digital::PinState;
use linux_embedded_hal::SysfsPin;

pub(crate) mod display;
pub(crate) mod touch;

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
