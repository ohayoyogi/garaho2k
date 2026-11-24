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

/// Tracks the right soft key independently from compositor key repeat.
#[derive(Default)]
pub struct RightSoftKey(Option<std::time::Instant>);
impl RightSoftKey {
    pub fn press(&mut self, now: std::time::Instant) {
        if self.0.is_none() {
            self.0 = Some(now);
        }
    }
    pub fn release(&mut self, now: std::time::Instant) -> bool {
        let expired = self.deadline().is_some_and(|deadline| now >= deadline);
        self.0 = None;
        expired
    }
    pub fn deadline(&self) -> Option<std::time::Instant> {
        self.0.map(|t| t + std::time::Duration::from_secs(1))
    }
    pub fn cancel(&mut self) {
        self.0 = None;
    }
}
#[cfg(test)]
mod hold_tests {
    use super::*;
    #[test]
    fn right_soft_hold_threshold_and_repeat() {
        let t = std::time::Instant::now();
        let mut key = RightSoftKey::default();
        key.press(t);
        key.press(t + std::time::Duration::from_millis(500));
        assert!(!key.release(t + std::time::Duration::from_millis(999)));
        key.press(t);
        assert!(key.release(t + std::time::Duration::from_secs(1)));
        assert!(key.deadline().is_none());
    }
}
