//! Portable ST7796 initialization with caller-owned interfaces and buffers.

use embedded_graphics::pixelcolor::Rgb565;
use embedded_hal::{delay::DelayNs, digital::OutputPin};
use mipidsi::interface::{Interface, InterfacePixelFormat};
use mipidsi::models::ST7796;
use mipidsi::options::{ColorInversion, Orientation};

pub use mipidsi::interface;
pub use mipidsi::options::{ColorOrder, Rotation};

/// Panel dimensions before rotation and the tested panel's color settings.
#[derive(Clone, Copy, Debug)]
pub struct Config {
    pub width: u16,
    pub height: u16,
    pub rotation: Rotation,
    pub color_order: ColorOrder,
}

impl Default for Config {
    fn default() -> Self {
        Self {
            width: 320,
            height: 480,
            rotation: Rotation::Deg0,
            color_order: ColorOrder::Bgr,
        }
    }
}

/// Synchronous RGB565 ST7796 driver.
pub type Driver<DI, RST> = mipidsi::Display<DI, ST7796, RST>;

/// Initialize the panel, preserving its horizontal flip and required color inversion.
///
/// The interface owns or borrows its transport and any scratch buffer; no buffer is allocated here.
pub fn init<DI, RST>(
    interface: DI,
    reset_pin: RST,
    config: &Config,
    delay: &mut impl DelayNs,
) -> Result<Driver<DI, RST>, mipidsi::InitError<DI::Error, RST::Error>>
where
    DI: Interface,
    Rgb565: InterfacePixelFormat<DI::Word>,
    RST: OutputPin,
{
    mipidsi::Builder::new(ST7796, interface)
        .reset_pin(reset_pin)
        .display_size(config.width, config.height)
        .orientation(Orientation::new().flip_horizontal().rotate(config.rotation))
        .color_order(config.color_order)
        .invert_colors(ColorInversion::Inverted)
        .init(delay)
}

/// Native asynchronous bindings, independent of any executor or allocator.
#[cfg(feature = "async")]
pub mod asynchronous {
    use embedded_hal::digital::OutputPin;
    use embedded_hal_async::delay::DelayNs;
    use lcd_async::interface::Interface;
    use lcd_async::models::ST7796;
    use lcd_async::options::{ColorInversion, ColorOrder, Orientation, Rotation};

    use super::Config;

    pub use lcd_async::interface;

    /// Native async RGB565 ST7796 driver.
    ///
    /// Use `show_raw_data(x, y, width, height, pixels).await` to send a caller-owned
    /// rectangular RGB565 image, including a single row or tile. A full framebuffer
    /// is not required. Supply two big-endian bytes per pixel on an 8-bit interface,
    /// or one RGB565 word per pixel on a 16-bit interface. The rectangle must be
    /// nonempty, fit the configured display, and match the supplied pixel count.
    pub type Driver<DI, RST> = lcd_async::Display<DI, ST7796, RST>;

    /// Initialize using native asynchronous transport and delay operations.
    pub async fn init<DI, RST>(
        interface: DI,
        reset_pin: RST,
        config: &Config,
        delay: &mut impl DelayNs,
    ) -> Result<Driver<DI, RST>, lcd_async::InitError<DI::Error, RST::Error>>
    where
        DI: Interface,
        RST: OutputPin,
    {
        let rotation = match config.rotation {
            super::Rotation::Deg0 => Rotation::Deg0,
            super::Rotation::Deg90 => Rotation::Deg90,
            super::Rotation::Deg180 => Rotation::Deg180,
            super::Rotation::Deg270 => Rotation::Deg270,
        };
        let color_order = match config.color_order {
            super::ColorOrder::Rgb => ColorOrder::Rgb,
            super::ColorOrder::Bgr => ColorOrder::Bgr,
        };

        lcd_async::Builder::new(ST7796, interface)
            .reset_pin(reset_pin)
            .display_size(config.width, config.height)
            .orientation(Orientation::new().flip_horizontal().rotate(rotation))
            .color_order(color_order)
            .invert_colors(ColorInversion::Inverted)
            .init(delay)
            .await
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use core::convert::Infallible;
    use embedded_graphics::prelude::*;
    use std::vec::Vec;

    #[derive(Debug, PartialEq, Eq)]
    enum IoError {
        Transfer,
    }

    #[derive(Default)]
    struct RecordingInterface {
        commands: Vec<(u8, Vec<u8>)>,
        pixels: Vec<u8>,
        fail_command: Option<u8>,
        #[cfg(feature = "async")]
        fail_data: bool,
    }

    impl RecordingInterface {
        fn command(&mut self, command: u8, args: &[u8]) -> Result<(), IoError> {
            if self.fail_command == Some(command) {
                return Err(IoError::Transfer);
            }
            self.commands.push((command, args.to_vec()));
            Ok(())
        }

        fn assert_panel_commands(&self, madctl: u8) {
            assert_eq!(
                self.commands,
                [
                    (0x11, Vec::new()),
                    (0x36, std::vec![madctl]),
                    (0x21, Vec::new()),
                    (0x3a, std::vec![0x55]),
                    (0x13, Vec::new()),
                    (0x29, Vec::new()),
                ]
            );
        }
    }

    impl Interface for RecordingInterface {
        type Word = u8;
        type Error = IoError;
        const KIND: interface::InterfaceKind = interface::InterfaceKind::Serial4Line;

        fn send_command(&mut self, command: u8, args: &[u8]) -> Result<(), Self::Error> {
            self.command(command, args)
        }

        fn send_pixels<const N: usize>(
            &mut self,
            pixels: impl IntoIterator<Item = [u8; N]>,
        ) -> Result<(), Self::Error> {
            for pixel in pixels {
                self.pixels.extend_from_slice(&pixel);
            }
            Ok(())
        }

        fn send_repeated_pixel<const N: usize>(
            &mut self,
            pixel: [u8; N],
            count: u32,
        ) -> Result<(), Self::Error> {
            for _ in 0..count {
                self.pixels.extend_from_slice(&pixel);
            }
            Ok(())
        }
    }

    #[derive(Default)]
    struct ResetPin {
        transitions: Vec<bool>,
    }

    impl embedded_hal::digital::ErrorType for ResetPin {
        type Error = Infallible;
    }

    impl OutputPin for ResetPin {
        fn set_low(&mut self) -> Result<(), Self::Error> {
            self.transitions.push(false);
            Ok(())
        }

        fn set_high(&mut self) -> Result<(), Self::Error> {
            self.transitions.push(true);
            Ok(())
        }
    }

    struct Delay;

    impl DelayNs for Delay {
        fn delay_ns(&mut self, _: u32) {}
    }

    fn configurations() -> impl Iterator<Item = (Config, u8)> {
        [
            (Rotation::Deg0, 0x40),
            (Rotation::Deg90, 0x20),
            (Rotation::Deg180, 0x80),
            (Rotation::Deg270, 0xe0),
        ]
        .into_iter()
        .flat_map(|(rotation, bits)| {
            [(ColorOrder::Rgb, 0), (ColorOrder::Bgr, 8)]
                .into_iter()
                .map(move |(color_order, color_bit)| {
                    (
                        Config {
                            width: 300,
                            height: 450,
                            rotation,
                            color_order,
                        },
                        bits | color_bit,
                    )
                })
        })
    }

    #[test]
    fn sync_initialization_preserves_panel_protocol_and_rotated_dimensions() {
        for (config, madctl) in configurations() {
            let mut interface = RecordingInterface::default();
            let mut reset = ResetPin::default();
            let display = init(&mut interface, &mut reset, &config, &mut Delay).unwrap();
            let expected_size = match config.rotation {
                Rotation::Deg0 | Rotation::Deg180 => Size::new(300, 450),
                Rotation::Deg90 | Rotation::Deg270 => Size::new(450, 300),
            };
            assert_eq!(display.size(), expected_size);
            display.release();
            interface.assert_panel_commands(madctl);
            assert_eq!(reset.transitions, [false, true]);
        }
    }

    #[test]
    fn sync_drawing_uses_configured_panel_window_and_rgb565_bytes() {
        let mut interface = RecordingInterface::default();
        let config = Config {
            width: 300,
            height: 450,
            ..Config::default()
        };
        let mut display = init(&mut interface, ResetPin::default(), &config, &mut Delay).unwrap();
        display
            .fill_contiguous(
                &embedded_graphics::primitives::Rectangle::new(Point::new(7, 11), Size::new(2, 1)),
                [Rgb565::RED, Rgb565::GREEN],
            )
            .unwrap();
        display.release();
        assert_eq!(interface.pixels, [0xf8, 0x00, 0x07, 0xe0]);
        assert_eq!(
            &interface.commands[6..],
            &[
                (0x2a, std::vec![0x00, 27, 0x00, 28]),
                (0x2b, std::vec![0x00, 11, 0x00, 11]),
                (0x2c, Vec::new()),
            ]
        );
    }

    #[test]
    fn sync_initialization_returns_transport_errors_without_display_on() {
        let mut interface = RecordingInterface {
            fail_command: Some(0x21),
            ..RecordingInterface::default()
        };
        assert!(matches!(
            init(
                &mut interface,
                ResetPin::default(),
                &Config::default(),
                &mut Delay
            ),
            Err(mipidsi::InitError::Interface(IoError::Transfer))
        ));
        assert!(!interface
            .commands
            .iter()
            .any(|(command, _)| *command == 0x29));
    }

    #[cfg(feature = "async")]
    mod async_tests {
        use super::*;
        use core::future::Future;
        use core::task::{Context, Poll, Waker};
        use std::sync::Arc;
        use std::task::Wake;

        impl lcd_async::interface::Interface for RecordingInterface {
            type Word = u8;
            type Error = IoError;
            const KIND: lcd_async::interface::InterfaceKind =
                lcd_async::interface::InterfaceKind::Serial4Line;

            async fn send_command(&mut self, command: u8, args: &[u8]) -> Result<(), Self::Error> {
                self.command(command, args)
            }

            async fn send_data_slice(&mut self, data: &[u8]) -> Result<(), Self::Error> {
                if self.fail_data {
                    return Err(IoError::Transfer);
                }
                self.pixels.extend_from_slice(data);
                Ok(())
            }
        }

        #[derive(Default)]
        struct AsyncDelay {
            pending_once: bool,
        }

        impl embedded_hal_async::delay::DelayNs for AsyncDelay {
            async fn delay_ns(&mut self, _: u32) {
                core::future::poll_fn(|cx| {
                    if core::mem::take(&mut self.pending_once) {
                        cx.waker().wake_by_ref();
                        Poll::Pending
                    } else {
                        Poll::Ready(())
                    }
                })
                .await
            }
        }

        struct TestWake;
        impl Wake for TestWake {
            fn wake(self: Arc<Self>) {}
        }

        fn waker() -> Waker {
            Waker::from(Arc::new(TestWake))
        }

        fn ready<T>(future: impl Future<Output = T>) -> T {
            let mut future = core::pin::pin!(future);
            match future.as_mut().poll(&mut Context::from_waker(&waker())) {
                Poll::Ready(value) => value,
                Poll::Pending => panic!("unexpectedly pending test I/O"),
            }
        }

        #[test]
        fn async_initialization_translates_all_rotations_and_color_orders() {
            for (config, madctl) in configurations() {
                let mut interface = RecordingInterface::default();
                let mut reset = ResetPin::default();
                let display = ready(asynchronous::init(
                    &mut interface,
                    &mut reset,
                    &config,
                    &mut AsyncDelay::default(),
                ))
                .unwrap();
                display.release();
                interface.assert_panel_commands(madctl);
                assert_eq!(reset.transitions, [false, true]);
            }
        }

        #[test]
        fn async_initialization_suspends_on_native_delay() {
            let mut interface = RecordingInterface::default();
            let mut reset = ResetPin::default();
            let mut delay = AsyncDelay { pending_once: true };
            let config = Config::default();
            {
                let mut future = core::pin::pin!(asynchronous::init(
                    &mut interface,
                    &mut reset,
                    &config,
                    &mut delay
                ));
                let waker = waker();
                let mut cx = Context::from_waker(&waker);
                assert!(future.as_mut().poll(&mut cx).is_pending());
                match future.as_mut().poll(&mut cx) {
                    Poll::Ready(Ok(display)) => {
                        display.release();
                    }
                    _ => panic!("initialization must resume after the delay"),
                }
            }
            interface.assert_panel_commands(0x48);
            assert_eq!(reset.transitions, [false, true]);
        }

        #[test]
        fn async_partial_image_uses_configured_window_without_framebuffer() {
            let mut interface = RecordingInterface::default();
            let config = Config {
                width: 300,
                height: 450,
                ..Config::default()
            };
            let mut display = ready(asynchronous::init(
                &mut interface,
                ResetPin::default(),
                &config,
                &mut AsyncDelay::default(),
            ))
            .unwrap();
            let tile = [0xf8, 0x00, 0x07, 0xe0];
            ready(display.show_raw_data(7, 11, 2, 1, &tile)).unwrap();
            display.release();
            assert_eq!(interface.pixels, tile);
            assert_eq!(
                &interface.commands[6..],
                &[
                    (0x2a, std::vec![0x00, 27, 0x00, 28]),
                    (0x2b, std::vec![0x00, 11, 0x00, 11]),
                    (0x2c, Vec::new()),
                ]
            );
        }

        #[test]
        fn async_initialization_returns_transport_errors_without_display_on() {
            let mut interface = RecordingInterface {
                fail_command: Some(0x21),
                ..RecordingInterface::default()
            };
            assert!(matches!(
                ready(asynchronous::init(
                    &mut interface,
                    ResetPin::default(),
                    &Config::default(),
                    &mut AsyncDelay::default()
                )),
                Err(lcd_async::InitError::Interface(IoError::Transfer))
            ));
            assert!(!interface
                .commands
                .iter()
                .any(|(command, _)| *command == 0x29));
        }

        #[test]
        fn async_partial_image_propagates_pixel_transfer_error() {
            let mut interface = RecordingInterface {
                fail_data: true,
                ..RecordingInterface::default()
            };
            let mut display = ready(asynchronous::init(
                &mut interface,
                ResetPin::default(),
                &Config::default(),
                &mut AsyncDelay::default(),
            ))
            .unwrap();
            assert_eq!(
                ready(display.show_raw_data(0, 0, 1, 1, &[0xf8, 0x00])),
                Err(IoError::Transfer)
            );
            display.release();
            assert!(interface.pixels.is_empty());
        }
    }
}
