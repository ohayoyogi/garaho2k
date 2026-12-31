// SPDX-License-Identifier: MIT OR Apache-2.0
pub mod device;
pub mod flashlite;
pub mod input;
pub mod pacing;
pub mod pixels;

pub mod softkeys;

/// Wayland app_id; also the desktop entry name and the soft-key client identity.
pub const APP_ID: &str = "org.bananui.FlashLitePlayer";
