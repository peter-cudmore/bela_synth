//! Portable FT6336U touch access and display-coordinate mapping.

use embedded_graphics::geometry::Point;

pub use ft6336u_driver::{GestureMode, TouchData, TouchPoint, TouchStatus, FT6336U as Touchscreen};

#[cfg(feature = "async")]
pub mod asynchronous;

/// Display geometry and the touch-coordinate transformation applied before bounds checking.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Transform {
    pub width: u16,
    pub height: u16,
    pub swap_xy: bool,
    pub invert_x: bool,
    pub invert_y: bool,
}

/// One active contact, retaining raw coordinates even when outside the display.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct ReportedTouch {
    pub raw_x: u16,
    pub raw_y: u16,
    pub mapped: Option<Point>,
}

/// A scan and the interrupt level sampled by the caller.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct TouchSnapshot {
    pub touch_count: u8,
    pub interrupt_low: bool,
    pub points: [Option<ReportedTouch>; 2],
}

/// Collect active contacts from both cached ID slots, including a remaining contact with ID 1.
pub fn map_touch_data(
    transform: &Transform,
    data: TouchData,
    interrupt_low: bool,
) -> TouchSnapshot {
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
            mapped: map_touch_point(transform, *point),
        });
    }

    TouchSnapshot {
        touch_count: data.touch_count,
        interrupt_low,
        points,
    }
}

/// Swap, mirror, and bounds-check a raw point without clamping or scaling it.
pub fn map_touch_point(transform: &Transform, point: TouchPoint) -> Option<Point> {
    let mut x = i32::from(point.x);
    let mut y = i32::from(point.y);

    if transform.swap_xy {
        core::mem::swap(&mut x, &mut y);
    }
    if transform.invert_x {
        x = i32::from(transform.width) - 1 - x;
    }
    if transform.invert_y {
        y = i32::from(transform.height) - 1 - y;
    }

    if x < 0 || y < 0 || x >= i32::from(transform.width) || y >= i32::from(transform.height) {
        return None;
    }

    Some(Point::new(x, y))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn transform() -> Transform {
        Transform {
            width: 320,
            height: 480,
            swap_xy: false,
            invert_x: false,
            invert_y: false,
        }
    }

    #[test]
    fn tracks_remaining_contact_after_first_contact_lifts() {
        let transform = transform();
        let mut data = TouchData {
            touch_count: 2,
            points: [
                TouchPoint {
                    status: TouchStatus::Touch,
                    x: 10,
                    y: 20,
                },
                TouchPoint {
                    status: TouchStatus::Stream,
                    x: 210,
                    y: 310,
                },
            ],
        };
        assert_eq!(
            map_touch_data(&transform, data, false).points,
            [
                Some(ReportedTouch {
                    raw_x: 10,
                    raw_y: 20,
                    mapped: Some(Point::new(10, 20))
                }),
                Some(ReportedTouch {
                    raw_x: 210,
                    raw_y: 310,
                    mapped: Some(Point::new(210, 310))
                }),
            ]
        );

        data.touch_count = 1;
        data.points[0].status = TouchStatus::Release;
        data.points[1].x = 240;
        data.points[1].y = 330;
        assert_eq!(
            map_touch_data(&transform, data, false).points,
            [
                Some(ReportedTouch {
                    raw_x: 240,
                    raw_y: 330,
                    mapped: Some(Point::new(240, 330))
                }),
                None,
            ]
        );

        data.touch_count = 0;
        data.points[1].status = TouchStatus::Release;
        assert_eq!(map_touch_data(&transform, data, false).points, [None, None]);
    }

    #[test]
    fn maps_touch_without_transform() {
        let mapped = map_touch_point(
            &transform(),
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
        let transform = Transform {
            width: 320,
            height: 480,
            swap_xy: true,
            invert_x: true,
            invert_y: true,
        };
        let mapped = map_touch_point(
            &transform,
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
        let mapped = map_touch_point(
            &transform(),
            TouchPoint {
                status: TouchStatus::Touch,
                x: 999,
                y: 999,
            },
        );
        assert_eq!(mapped, None);
    }
}
