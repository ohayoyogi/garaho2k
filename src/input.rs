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
        assert_eq!(from_keysym(0), None);
    }
}
