use std::fs::File;
use std::io::{Read as _, Seek as _};
use std::os::fd::AsFd;
use std::thread;
use std::time::{Duration, Instant};

use anyhow::{anyhow, bail, Context, Result};
use display_touch_tester::touch::{
    map_touch_data, GestureMode, TouchSnapshot, Touchscreen, Transform,
};
use embedded_hal::digital::{InputPin as _, OutputPin as _, PinState};
use linux_embedded_hal::{I2cdev, SysfsPin};
use nix::errno::Errno;
use nix::poll::{poll, PollFd, PollFlags};
use sysfs_gpio::{Edge, Pin};

use super::{open_input_pin, open_output_pin};
use crate::{log_status, Config};

pub(crate) struct TouchContext {
    driver: Touchscreen<I2cdev>,
    interrupt: SysfsPin,
    pub(crate) events: Option<TouchInterrupt>,
    previous_mode: Option<GestureMode>,
}

pub(crate) struct TouchInterrupt {
    value: File,
    pin: Pin,
    previous_edge: Edge,
}

pub(crate) fn init_touch(config: &Config) -> Result<TouchContext> {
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
    let mut driver = Touchscreen::new(i2c);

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
        let mut events = Self {
            value,
            pin,
            previous_edge,
        };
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
        self.value
            .rewind()
            .context("rewind touch GPIO event source")?;
        let mut value = [0_u8; 1];
        self.value
            .read_exact(&mut value)
            .context("acknowledge touch GPIO event")?;
        Ok(())
    }

    pub(crate) fn wait(&mut self, timeout: Option<Duration>) -> Result<bool> {
        if !wait_for_event(
            &self.value,
            PollFlags::POLLPRI | PollFlags::POLLERR,
            timeout,
        )? {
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
                let ready = descriptors[0]
                    .revents()
                    .context("unknown touch GPIO event flags")?;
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

pub(crate) fn read_touch_snapshot(
    touch: &mut TouchContext,
    config: &Config,
) -> Result<TouchSnapshot> {
    let data = touch
        .driver
        .scan()
        .map_err(|error| anyhow!("poll FT6336U touch data: {error:?}"))?;
    let interrupt_low = touch
        .interrupt
        .is_low()
        .context("read touch interrupt GPIO")?;
    let transform = Transform {
        width: config.display_width,
        height: config.display_height,
        swap_xy: config.touch_swap_xy,
        invert_x: config.touch_invert_x,
        invert_y: config.touch_invert_y,
    };
    Ok(map_touch_data(&transform, data, interrupt_low))
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Write as _;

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
        let error = wait_for_event(&source, PollFlags::POLLIN, Some(Duration::from_millis(100)))
            .unwrap_err();
        assert!(error.to_string().contains("closed or invalid"));
    }
}
