// SPDX-License-Identifier: MIT OR Apache-2.0
use ruffle_core::{
    Player,
    events::{LogicalKey, PlayerEvent, TextControlCode},
};
use std::ops::ControlFlow;

/// Logical keys independent of the Wayland and Ruffle APIs.
#[derive(Debug, PartialEq, Eq)]
pub enum Key {
    Character(char),
    Up,
    Down,
    Left,
    Right,
    Enter,
    PageUp,
    PageDown,
    Backspace,
    Function(u8),
    Call,
    End,
}

/// Map XKB keysyms used by the KYF31 keyboard.
pub fn from_keysym(sym: u32) -> Option<Key> {
    Some(match sym {
        0x30..=0x39 | 0x2a | 0x23 => Key::Character(char::from_u32(sym)?),
        // The KYF31 layout (/usr/share/X11/xkb/symbols/kyf31) sends the evdev-derived XF86
        // keysyms for the keypad: NumericStar/Pound and, for the soft keys, KbdLcdMenu1/2.
        0x1008120a => Key::Character('*'),
        0x1008120b => Key::Character('#'),
        0x100812b8 => Key::PageUp,
        0x100812b9 => Key::PageDown,
        0xff52 => Key::Up,
        0xff54 => Key::Down,
        0xff51 => Key::Left,
        0xff53 => Key::Right,
        0xff0d => Key::Enter,
        0xff08 => Key::Backspace,
        0xffbe => Key::PageUp,
        0xffbf => Key::PageDown,
        0xffc0..=0xffc4 => Key::Function((sym - 0xffbd) as u8),
        0x100811bd => Key::Call,
        0x100811be => Key::End,
        _ => return None,
    })
}

/// A held Clear must never delete a second character or exit after focus moves.
pub fn may_repeat(sym: u32) -> bool {
    from_keysym(sym) != Some(Key::Backspace)
}

/// Dispatch a foreground key. Break means a normal exit back to the opener.
/// Consume Clear here to avoid double deletion by an SWF key listener.
pub fn handle_key(player: &mut Player, flash_lite: bool, sym: u32, down: bool) -> ControlFlow<()> {
    let Some(key) = from_keysym(sym) else {
        if std::env::var_os("FLASHLITE_TRACE").is_some() {
            eprintln!("key sym {sym:#x} {} unmapped", if down { "down" } else { "up" });
        }
        return ControlFlow::Continue(());
    };
    if key == Key::Backspace {
        if !down {
            return ControlFlow::Continue(());
        }
        let selection = player.mutate_with_update_context(|context| {
            context
                .focus_tracker
                .get_as_edit_text()
                .filter(|text| text.is_editable())
                .map(|text| text.selection().is_some_and(|s| !s.is_caret()))
        });
        let Some(selected) = selection else {
            return ControlFlow::Break(());
        };
        // AVM1 selects the entire field on focus. Collapse a range at its
        // end before deleting, but never move an existing caret.
        if selected {
            player.handle_event(PlayerEvent::TextControl {
                code: TextControlCode::MoveRight,
            });
        }
        player.handle_event(PlayerEvent::TextControl {
            code: TextControlCode::Backspace,
        });
    } else if flash_lite {
        if let Some(k) = phone_key(&key) {
            let handled = player.handle_phone_key(k, down);
            if std::env::var_os("FLASHLITE_TRACE").is_some() {
                eprintln!("key {k:?} {} handled={handled}", if down { "down" } else { "up" });
            }
        }
    } else if let Some(descriptor) = descriptor(sym) {
        let logical = descriptor.logical_key;
        player.handle_event(if down {
            PlayerEvent::KeyDown { key: descriptor }
        } else {
            PlayerEvent::KeyUp { key: descriptor }
        });
        if down && let LogicalKey::Character(codepoint) = logical {
            player.handle_event(PlayerEvent::TextInput { codepoint });
        }
    }
    ControlFlow::Continue(())
}

/// The Flash Lite handset key for a logical key; `None` for keys the player handles itself.
pub fn phone_key(key: &Key) -> Option<ruffle_core::PhoneKey> {
    use ruffle_core::PhoneKey as P;
    Some(match key {
        Key::Character(c @ '0'..='9') => P::Digit(*c as u8 - b'0'),
        Key::Character('*') => P::Star,
        Key::Character('#') => P::Pound,
        Key::Character(_) => return None,
        Key::Up => P::Up,
        Key::Down => P::Down,
        Key::Left => P::Left,
        Key::Right => P::Right,
        Key::Enter => P::Select,
        Key::PageUp => P::SoftLeft,
        Key::PageDown => P::SoftRight,
        Key::Backspace => P::Clear,
        // F3..F7 (mail, browser, engraved F1-F3) become SOFT3..SOFT7.
        Key::Function(n @ 3..=7) => P::Soft(*n),
        Key::Function(_) => return None,
        Key::Call => P::Send,
        Key::End => P::End,
    })
}

/// Parse FRAME:KEY[:DURATION] into (frame, keysym, pressed) events, skipping invalid entries.
pub fn key_script(script: &str) -> Vec<(u32, u32, bool)> {
    let mut events = Vec::new();
    for item in script.split(',') {
        let mut fields = item.trim().split(':');
        let Some(frame) = fields.next().and_then(|s| s.parse::<u32>().ok()) else {
            continue;
        };
        let sym = match fields.next() {
            Some(k) if matches!(k.as_bytes(), [b'0'..=b'9' | b'*' | b'#']) => {
                u32::from(k.as_bytes()[0])
            }
            Some("U") => 0xff52,
            Some("D") => 0xff54,
            Some("L") => 0xff51,
            Some("R") => 0xff53,
            Some("S") => 0xff0d,
            Some("[") => 0xffbe,
            Some("]") => 0xffbf,
            Some("C") => 0xff08,
            _ => continue,
        };
        let Ok(duration) = fields.next().unwrap_or("1").parse::<u32>() else {
            continue;
        };
        if duration == 0 || fields.next().is_some() {
            continue;
        }
        if let Some(release) = frame.checked_add(duration) {
            events.push((frame, sym, true));
            events.push((release, sym, false));
        }
    }
    events
}

/// Build Ruffle's logical and distinct physical key identities from a phone keysym.
pub fn descriptor(sym: u32) -> Option<ruffle_core::events::KeyDescriptor> {
    use ruffle_core::events::{
        KeyDescriptor, KeyLocation, LogicalKey as L, NamedKey as N, PhysicalKey as P,
    };
    let (logical, physical) = match from_keysym(sym)? {
        Key::Character(c) => (
            L::Character(c),
            match c {
                '0' => P::Digit0,
                '1' => P::Digit1,
                '2' => P::Digit2,
                '3' => P::Digit3,
                '4' => P::Digit4,
                '5' => P::Digit5,
                '6' => P::Digit6,
                '7' => P::Digit7,
                '8' => P::Digit8,
                '9' => P::Digit9,
                '*' => P::NumpadMultiply,
                '#' => P::Backslash,
                _ => return None,
            },
        ),
        Key::Up => (L::Named(N::ArrowUp), P::ArrowUp),
        Key::Down => (L::Named(N::ArrowDown), P::ArrowDown),
        Key::Left => (L::Named(N::ArrowLeft), P::ArrowLeft),
        Key::Right => (L::Named(N::ArrowRight), P::ArrowRight),
        Key::Enter => (L::Named(N::Enter), P::Enter),
        Key::Backspace => (L::Named(N::Backspace), P::Backspace),
        Key::PageUp => (L::Named(N::PageUp), P::PageUp),
        Key::PageDown => (L::Named(N::PageDown), P::PageDown),
        _ => return None,
    };
    Some(KeyDescriptor {
        physical_key: physical,
        logical_key: logical,
        key_location: KeyLocation::Standard,
    })
}
#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn clear_key() {
        use ruffle_core::events::{NamedKey, PhysicalKey};
        assert_eq!(from_keysym(0xff08), Some(Key::Backspace));
        assert_eq!(phone_key(&Key::Backspace), Some(ruffle_core::PhoneKey::Clear));
        let key = descriptor(0xff08).unwrap();
        assert_eq!(key.physical_key, PhysicalKey::Backspace);
        assert_eq!(key.logical_key, LogicalKey::Named(NamedKey::Backspace));
        assert!(!may_repeat(0xff08));
        assert_eq!(key_script("1:C"), [(1, 0xff08, true), (2, 0xff08, false)]);
    }

    #[test]
    fn soft_right_keys_and_scripted_hold() {
        for sym in [0xffbf, 0x100812b9] {
            assert!(may_repeat(sym));
            assert_eq!(
                phone_key(&from_keysym(sym).unwrap()),
                Some(ruffle_core::PhoneKey::SoftRight)
            );
        }
        assert_eq!(
            key_script("2:]:24,3:C:0,4:C:bad,4294967295:C"),
            [(2, 0xffbf, true), (26, 0xffbf, false)]
        );
    }

    #[test]
    fn phone_keys() {
        assert_eq!(from_keysym(0xffbe), Some(Key::PageUp));
        assert_eq!(from_keysym(0xffbf), Some(Key::PageDown));
        assert_eq!(from_keysym(0x23), Some(Key::Character('#')));
        assert_eq!(from_keysym(0xff52), Some(Key::Up));
        assert_eq!(from_keysym(0x100811be), Some(Key::End));
        assert_eq!(from_keysym(0x100812b8), Some(Key::PageUp));
        assert_eq!(from_keysym(0x100812b9), Some(Key::PageDown));
        assert_eq!(from_keysym(0x1008120a), Some(Key::Character('*')));
        assert_eq!(from_keysym(0x1008120b), Some(Key::Character('#')));
        assert_eq!(from_keysym(0), None);
    }

    #[test]
    fn handset_keys() {
        use ruffle_core::PhoneKey as P;
        assert_eq!(phone_key(&Key::Character('7')), Some(P::Digit(7)));
        assert_eq!(phone_key(&Key::Character('*')), Some(P::Star));
        assert_eq!(phone_key(&Key::Character('#')), Some(P::Pound));
        assert_eq!(phone_key(&Key::Enter), Some(P::Select));
        assert_eq!(phone_key(&Key::PageUp), Some(P::SoftLeft));
        assert_eq!(phone_key(&Key::PageDown), Some(P::SoftRight));
        assert_eq!(phone_key(&Key::Function(3)), Some(P::Soft(3)));
        assert_eq!(phone_key(&Key::Function(8)), None);
        assert_eq!(phone_key(&Key::Call), Some(P::Send));
        let a = descriptor('1' as u32).unwrap();
        let b = descriptor('2' as u32).unwrap();
        assert_ne!(a.physical_key, b.physical_key);
        assert_eq!(
            descriptor(0xffbf).unwrap().logical_key,
            ruffle_core::events::LogicalKey::Named(ruffle_core::events::NamedKey::PageDown)
        );
    }
}
