//! Native asynchronous FT6336U I2C access, without an executor or allocation.
//!
//! Reset sequencing, GPIO ownership, interrupt waiting, and scan scheduling belong to the caller.
//! Await an interrupt using the platform's GPIO facilities before calling [`Touchscreen::scan`]
//! for event-driven operation; enabling trigger mode alone does not wait for an interrupt.

use embedded_hal_async::i2c::I2c;
use ft6336u_driver::{
    ADDR_CHIP_ID, ADDR_FIRMWARE_ID, ADDR_G_MODE, ADDR_TD_STATUS, ADDR_TOUCH1_ID, ADDR_TOUCH1_X,
    ADDR_TOUCH1_Y, ADDR_TOUCH2_ID, ADDR_TOUCH2_X, ADDR_TOUCH2_Y, I2C_ADDR,
};

pub use ft6336u_driver::Error;

use super::{GestureMode, TouchData, TouchStatus};

/// FT6336U access over an asynchronous embedded-hal I2C bus.
///
/// Contacts retain the synchronous driver's ID-indexed cache and Touch/Stream/Release semantics.
/// A failed or cancelled scan does not commit partially read contacts to that cache.
pub struct Touchscreen<I2C> {
    i2c: I2C,
    touch_data: TouchData,
}

impl<I2C> Touchscreen<I2C>
where
    I2C: I2c,
{
    /// Own the I2C bus. The caller must reset and initialize the hardware as required.
    pub fn new(i2c: I2C) -> Self {
        Self {
            i2c,
            touch_data: TouchData::default(),
        }
    }

    /// Recover the owned I2C bus.
    pub fn into_inner(self) -> I2C {
        self.i2c
    }

    async fn read_byte(&mut self, register: u8) -> Result<u8, Error<I2C::Error>> {
        let mut value = [0];
        self.i2c
            .write_read(I2C_ADDR, &[register], &mut value)
            .await?;
        Ok(value[0])
    }

    async fn read_coordinate(&mut self, register: u8) -> Result<u16, Error<I2C::Error>> {
        let mut value = [0; 2];
        self.i2c
            .write_read(I2C_ADDR, &[register], &mut value)
            .await?;
        Ok((u16::from(value[0] & 0x0f) << 8) | u16::from(value[1]))
    }

    /// Read the chip ID register (normally 0x64).
    pub async fn read_chip_id(&mut self) -> Result<u8, Error<I2C::Error>> {
        self.read_byte(ADDR_CHIP_ID).await
    }

    /// Read the firmware ID register.
    pub async fn read_firmware_id(&mut self) -> Result<u8, Error<I2C::Error>> {
        self.read_byte(ADDR_FIRMWARE_ID).await
    }

    /// Read the raw gesture/interrupt mode register.
    pub async fn read_g_mode(&mut self) -> Result<u8, Error<I2C::Error>> {
        self.read_byte(ADDR_G_MODE).await
    }

    /// Configure polling or interrupt-triggered reporting, without managing or waiting on GPIO.
    pub async fn write_g_mode(&mut self, mode: GestureMode) -> Result<(), Error<I2C::Error>> {
        self.i2c.write(I2C_ADDR, &[ADDR_G_MODE, mode as u8]).await?;
        Ok(())
    }

    async fn read_contact(
        &mut self,
        data: &mut TouchData,
        id_register: u8,
        x_register: u8,
        y_register: u8,
    ) -> Result<Option<usize>, Error<I2C::Error>> {
        let id = usize::from(self.read_byte(id_register).await? >> 4);
        // Match the synchronous driver: unsupported IDs leave the cached slots untouched.
        if id >= data.points.len() {
            return Ok(None);
        }
        let point = &mut data.points[id];
        point.status = match point.status {
            TouchStatus::Release => TouchStatus::Touch,
            _ => TouchStatus::Stream,
        };
        point.x = self.read_coordinate(x_register).await?;
        point.y = self.read_coordinate(y_register).await?;
        Ok(Some(id))
    }

    /// Scan contacts, keeping each contact in its controller-ID slot, as in the sync driver.
    ///
    /// The raw low-nibble touch count is preserved. Only successful scans advance the cache;
    /// transport failures are returned as [`Error::I2c`].
    pub async fn scan(&mut self) -> Result<TouchData, Error<I2C::Error>> {
        let mut data = self.touch_data;
        data.touch_count = self.read_byte(ADDR_TD_STATUS).await? & 0x0f;
        if data.touch_count == 0 {
            data.points[0].status = TouchStatus::Release;
            data.points[1].status = TouchStatus::Release;
        } else {
            let first_id = self
                .read_contact(&mut data, ADDR_TOUCH1_ID, ADDR_TOUCH1_X, ADDR_TOUCH1_Y)
                .await?;
            if data.touch_count == 1 {
                if let Some(id) = first_id {
                    data.points[(!id) & 0x01].status = TouchStatus::Release;
                }
            } else {
                self.read_contact(&mut data, ADDR_TOUCH2_ID, ADDR_TOUCH2_X, ADDR_TOUCH2_Y)
                    .await?;
            }
        }
        self.touch_data = data;
        Ok(data)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use core::future::{poll_fn, Future};
    use core::marker::PhantomData;
    use core::pin::pin;
    use core::task::{Context, Poll, Waker};
    use embedded_hal::i2c::{ErrorKind, ErrorType, Operation};

    use crate::touch::{map_touch_data, Touchscreen as SyncTouchscreen, Transform};

    #[derive(Clone, Copy, Debug)]
    enum Step<'a> {
        Read(u8, &'a [u8]),
        Write(u8, u8),
        FailRead(u8),
        FailWrite(u8, u8),
    }

    #[derive(Clone, Copy, Debug, PartialEq, Eq)]
    struct BusError;

    impl embedded_hal::i2c::Error for BusError {
        fn kind(&self) -> ErrorKind {
            ErrorKind::Bus
        }
    }

    // The raw-pointer marker deliberately makes the fake non-Send. Both APIs accept it.
    struct Bus<'a> {
        steps: &'a [Step<'a>],
        next: usize,
        non_send: PhantomData<*const ()>,
    }

    impl<'a> Bus<'a> {
        fn new(steps: &'a [Step<'a>]) -> Self {
            Self {
                steps,
                next: 0,
                non_send: PhantomData,
            }
        }

        fn execute(
            &mut self,
            address: u8,
            operations: &mut [Operation<'_>],
        ) -> Result<(), BusError> {
            assert_eq!(address, 0x38);
            let step = self.steps[self.next];
            self.next += 1;
            match (step, operations) {
                (
                    Step::Read(register, bytes),
                    [Operation::Write(command), Operation::Read(output)],
                ) => {
                    assert_eq!(*command, &[register]);
                    output.copy_from_slice(bytes);
                    Ok(())
                }
                (Step::FailRead(register), [Operation::Write(command), Operation::Read(_)]) => {
                    assert_eq!(*command, &[register]);
                    Err(BusError)
                }
                (Step::Write(register, value), [Operation::Write(command)]) => {
                    assert_eq!(*command, &[register, value]);
                    Ok(())
                }
                (Step::FailWrite(register, value), [Operation::Write(command)]) => {
                    assert_eq!(*command, &[register, value]);
                    Err(BusError)
                }
                _ => panic!("unexpected I2C transaction for {step:?}"),
            }
        }

        fn assert_complete(&self) {
            assert_eq!(self.next, self.steps.len());
        }
    }

    impl ErrorType for Bus<'_> {
        type Error = BusError;
    }

    impl I2c for Bus<'_> {
        async fn transaction(
            &mut self,
            address: u8,
            operations: &mut [Operation<'_>],
        ) -> Result<(), Self::Error> {
            // Every bus operation actually suspends once before completing.
            let mut pending = true;
            poll_fn(|cx| {
                if pending {
                    pending = false;
                    cx.waker().wake_by_ref();
                    Poll::Pending
                } else {
                    Poll::Ready(())
                }
            })
            .await;
            self.execute(address, operations)
        }
    }

    impl embedded_hal::i2c::I2c for Bus<'_> {
        fn transaction(
            &mut self,
            address: u8,
            operations: &mut [Operation<'_>],
        ) -> Result<(), Self::Error> {
            self.execute(address, operations)
        }
    }

    fn complete<F: Future>(future: F) -> F::Output {
        let mut future = pin!(future);
        let mut context = Context::from_waker(Waker::noop());
        for _ in 0..128 {
            if let Poll::Ready(result) = future.as_mut().poll(&mut context) {
                return result;
            }
        }
        panic!("scripted I2C future failed to complete");
    }

    #[test]
    fn reads_identification_and_configures_interrupt_mode() {
        let steps = [
            Step::Read(0xa3, &[0x64]),
            Step::Read(0xa6, &[0x12]),
            Step::Read(0xa4, &[0]),
            Step::Write(0xa4, 1),
            Step::Read(0xa4, &[1]),
            Step::Write(0xa4, 0),
        ];
        let mut touch = Touchscreen::new(Bus::new(&steps));
        assert_eq!(complete(touch.read_chip_id()).unwrap(), 0x64);
        assert_eq!(complete(touch.read_firmware_id()).unwrap(), 0x12);
        assert_eq!(complete(touch.read_g_mode()).unwrap(), 0);
        complete(touch.write_g_mode(GestureMode::Trigger)).unwrap();
        assert_eq!(complete(touch.read_g_mode()).unwrap(), 1);
        complete(touch.write_g_mode(GestureMode::Polling)).unwrap();
        touch.into_inner().assert_complete();
    }

    #[test]
    fn scans_match_sync_through_remaining_id_one_release_and_retouch() {
        let steps = [
            Step::Read(0x02, &[0xf2]),
            Step::Read(0x05, &[0x01]),
            Step::Read(0x03, &[0xc0, 10]),
            Step::Read(0x05, &[0x01, 0x2c]),
            Step::Read(0x0b, &[0x11]),
            Step::Read(0x09, &[0x80, 210]),
            Step::Read(0x0b, &[0x11, 0x36]),
            Step::Read(0x02, &[1]),
            Step::Read(0x05, &[0x11]),
            Step::Read(0x03, &[0xc0, 240]),
            Step::Read(0x05, &[0x11, 0x4a]),
            Step::Read(0x02, &[0xb0]),
            Step::Read(0x02, &[1]),
            Step::Read(0x05, &[0]),
            Step::Read(0x03, &[0, 12]),
            Step::Read(0x05, &[0, 34]),
        ];
        let transform = Transform {
            width: 320,
            height: 480,
            swap_xy: false,
            invert_x: false,
            invert_y: false,
        };
        let mut asynchronous = Touchscreen::new(Bus::new(&steps));
        let mut synchronous_bus = Bus::new(&steps);
        let mut synchronous = SyncTouchscreen::new(&mut synchronous_bus);
        let expected_statuses = [
            [TouchStatus::Touch, TouchStatus::Touch],
            [TouchStatus::Release, TouchStatus::Stream],
            [TouchStatus::Release, TouchStatus::Release],
            [TouchStatus::Touch, TouchStatus::Release],
        ];
        for (scan, statuses) in expected_statuses.iter().enumerate() {
            let data = complete(asynchronous.scan()).unwrap();
            let sync_data = synchronous.scan().unwrap();
            assert_eq!(data.touch_count, sync_data.touch_count);
            for id in 0..2 {
                assert_eq!(data.points[id].status, statuses[id]);
                assert_eq!(data.points[id].status, sync_data.points[id].status);
                assert_eq!(data.points[id].x, sync_data.points[id].x);
                assert_eq!(data.points[id].y, sync_data.points[id].y);
            }
            let snapshot = map_touch_data(&transform, data, true);
            assert_eq!(snapshot, map_touch_data(&transform, sync_data, true));
            if scan == 1 {
                assert_eq!(snapshot.touch_count, 1);
                assert_eq!(snapshot.points[0].unwrap().raw_x, 240);
                assert_eq!(snapshot.points[0].unwrap().raw_y, 330);
                assert_eq!(snapshot.points[1], None);
            } else if scan == 2 {
                assert_eq!(snapshot.points, [None, None]);
            }
        }
        asynchronous.into_inner().assert_complete();
        synchronous_bus.assert_complete();
    }

    #[test]
    fn propagates_identification_and_mode_transport_failures() {
        let steps = [
            Step::FailRead(0xa3),
            Step::FailRead(0xa6),
            Step::FailRead(0xa4),
            Step::FailWrite(0xa4, 1),
        ];
        let mut touch = Touchscreen::new(Bus::new(&steps));
        assert!(matches!(
            complete(touch.read_chip_id()),
            Err(Error::I2c(BusError))
        ));
        assert!(matches!(
            complete(touch.read_firmware_id()),
            Err(Error::I2c(BusError))
        ));
        assert!(matches!(
            complete(touch.read_g_mode()),
            Err(Error::I2c(BusError))
        ));
        assert!(matches!(
            complete(touch.write_g_mode(GestureMode::Trigger)),
            Err(Error::I2c(BusError))
        ));
        touch.into_inner().assert_complete();
    }

    #[test]
    fn failed_scans_propagate_every_read_error_without_advancing_contacts() {
        let successful = [
            Step::Read(0x02, &[2]),
            Step::Read(0x05, &[0]),
            Step::Read(0x03, &[0, 10]),
            Step::Read(0x05, &[0, 20]),
            Step::Read(0x0b, &[0x10]),
            Step::Read(0x09, &[0, 30]),
            Step::Read(0x0b, &[0x10, 40]),
        ];
        for failed_read in 0..successful.len() {
            let mut steps = [Step::Read(0x02, &[0]); 14];
            steps[..=failed_read].copy_from_slice(&successful[..=failed_read]);
            let Step::Read(register, _) = steps[failed_read] else {
                unreachable!()
            };
            steps[failed_read] = Step::FailRead(register);
            steps[failed_read + 1..failed_read + 8].copy_from_slice(&successful);
            let mut touch = Touchscreen::new(Bus::new(&steps[..failed_read + 8]));
            assert!(matches!(complete(touch.scan()), Err(Error::I2c(BusError))));
            let data = complete(touch.scan()).unwrap();
            assert_eq!(data.points[0].status, TouchStatus::Touch);
            assert_eq!(data.points[1].status, TouchStatus::Touch);
            assert_eq!((data.points[0].x, data.points[0].y), (10, 20));
            assert_eq!((data.points[1].x, data.points[1].y), (30, 40));
            touch.into_inner().assert_complete();
        }
    }

    #[test]
    fn cancelled_scan_does_not_advance_cached_contact_status() {
        let steps = [
            Step::Read(0x02, &[1]),
            Step::Read(0x05, &[0]),
            Step::Read(0x02, &[1]),
            Step::Read(0x05, &[0]),
            Step::Read(0x03, &[0, 12]),
            Step::Read(0x05, &[0, 34]),
        ];
        let mut touch = Touchscreen::new(Bus::new(&steps));
        {
            let mut scan = pin!(touch.scan());
            let mut context = Context::from_waker(Waker::noop());
            // Suspend at count, then ID, then X. The first two reads have completed.
            for _ in 0..3 {
                assert!(scan.as_mut().poll(&mut context).is_pending());
            }
        }
        let data = complete(touch.scan()).unwrap();
        assert_eq!(data.points[0].status, TouchStatus::Touch);
        assert_eq!((data.points[0].x, data.points[0].y), (12, 34));
        touch.into_inner().assert_complete();
    }
}
