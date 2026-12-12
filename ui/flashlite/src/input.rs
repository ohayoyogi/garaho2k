use std::time::{Duration, Instant};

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

/// The exit deadline for a held right soft key, tracked by physical key code.
#[derive(Default)]
pub struct SoftRightHold {
    held: Option<(u32, Instant)>,
}

impl SoftRightHold {
    pub fn press(&mut self, key: u32, now: Instant) {
        // A repeat must keep the original deadline.
        self.held
            .get_or_insert_with(|| (key, now + Duration::from_secs(1)));
    }

    pub fn release(&mut self, key: u32) {
        if self.held.is_some_and(|(held, _)| held == key) {
            self.cancel();
        }
    }

    pub fn cancel(&mut self) {
        self.held = None;
    }

    pub fn deadline(&self) -> Option<Instant> {
        self.held.map(|(_, deadline)| deadline)
    }

    pub fn expired(&self, now: Instant) -> bool {
        self.deadline().is_some_and(|deadline| now >= deadline)
    }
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

/// Parse "FRAME:KEY,..." (see FLASHLITE_KEYS); entries that do not parse are skipped.
pub fn key_script(script: &str) -> Vec<(u32, ruffle_core::PhoneKey)> {
    use ruffle_core::PhoneKey as P;
    script
        .split(',')
        .filter_map(|item| {
            let (frame, key) = item.trim().split_once(':')?;
            let key = match key {
                d @ ("0" | "1" | "2" | "3" | "4" | "5" | "6" | "7" | "8" | "9") => {
                    P::Digit(d.as_bytes()[0] - b'0')
                }
                "*" => P::Star,
                "#" => P::Pound,
                "U" => P::Up,
                "D" => P::Down,
                "L" => P::Left,
                "R" => P::Right,
                "S" => P::Select,
                "[" => P::SoftLeft,
                "]" => P::SoftRight,
                _ => return None,
            };
            Some((frame.parse().ok()?, key))
        })
        .collect()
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
    fn soft_right_hold_expires_after_one_second() {
        let now = Instant::now();
        let mut hold = SoftRightHold::default();
        assert_eq!(hold.deadline(), None);
        hold.press(1, now);
        assert_eq!(hold.deadline(), Some(now + Duration::from_secs(1)));
        assert!(!hold.expired(now + Duration::from_millis(999)));
        assert!(hold.expired(now + Duration::from_secs(1)));
        assert!(hold.expired(now + Duration::from_millis(1001)));
    }

    #[test]
    fn soft_right_repeat_keeps_original_deadline() {
        let now = Instant::now();
        let mut hold = SoftRightHold::default();
        hold.press(1, now);
        hold.press(1, now + Duration::from_millis(600));
        assert_eq!(hold.deadline(), Some(now + Duration::from_secs(1)));
    }

    #[test]
    fn soft_right_release_cancels_hold() {
        let now = Instant::now();
        let mut hold = SoftRightHold::default();
        hold.press(1, now);
        hold.release(2);
        assert_eq!(hold.deadline(), Some(now + Duration::from_secs(1)));
        hold.release(1);
        assert_eq!(hold.deadline(), None);
        assert!(!hold.expired(now + Duration::from_secs(1)));
    }

    #[test]
    fn soft_right_focus_loss_cancels_hold() {
        let now = Instant::now();
        let mut hold = SoftRightHold::default();
        hold.press(1, now);
        hold.cancel();
        assert_eq!(hold.deadline(), None);
        assert!(!hold.expired(now + Duration::from_secs(1)));
        hold.press(1, now + Duration::from_millis(500));
        assert_eq!(hold.deadline(), Some(now + Duration::from_millis(1500)));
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
