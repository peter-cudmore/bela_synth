#![no_std]

//! ST7796 display and FT6336U touch bindings over embedded HAL traits.
//!
//! Synchronous bindings are always available. The `async` feature adds native
//! asynchronous HAL bindings without requiring an allocator or an executor.
//! The default `linux` feature enables the separate Linux tester binary; disable
//! default features when using this library on a bare-metal target.

#[cfg(test)]
extern crate std;

pub mod display;
pub mod touch;
