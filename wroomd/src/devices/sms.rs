//! Decoding a received SMS: the SMS-DELIVER TPDU of 3GPP TS 23.040 (QMI leaves the SMSC
//! address out).

use std::fmt;

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Message {
    pub sender: String,
    pub text: String,
    /// The service centre time stamp, "YYYY-MM-DD hh:mm:ss+hh:mm".
    pub time: String,
    /// For a part of a longer message: (reference, total parts, this part, from 1).
    pub part: Option<(u16, u8, u8)>,
}

#[derive(Debug)]
pub struct DecodeError(&'static str);

impl fmt::Display for DecodeError {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        write!(f, "bad SMS-DELIVER: {}", self.0)
    }
}

impl std::error::Error for DecodeError {}

/// GSM 03.38 default alphabet.
const GSM7: [char; 128] = [
    '@', '£', '$', '¥', 'è', 'é', 'ù', 'ì', 'ò', 'Ç', '\n', 'Ø', 'ø', '\r', 'Å', 'å', //
    'Δ', '_', 'Φ', 'Γ', 'Λ', 'Ω', 'Π', 'Ψ', 'Σ', 'Θ', 'Ξ', '\x1b', 'Æ', 'æ', 'ß', 'É', //
    ' ', '!', '"', '#', '¤', '%', '&', '\'', '(', ')', '*', '+', ',', '-', '.', '/', //
    '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', ':', ';', '<', '=', '>', '?', //
    '¡', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', //
    'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', 'Ä', 'Ö', 'Ñ', 'Ü', '§', //
    '¿', 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', //
    'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z', 'ä', 'ö', 'ñ', 'ü', 'à', //
];

/// The extension table, after an escape (0x1b).
fn gsm7_extension(c: u8) -> Option<char> {
    Some(match c {
        0x0a => '\x0c',
        0x14 => '^',
        0x28 => '{',
        0x29 => '}',
        0x2f => '\\',
        0x3c => '[',
        0x3d => '~',
        0x3e => ']',
        0x40 => '|',
        0x65 => '€',
        _ => return None,
    })
}

/// `count` septets packed from bit `skip_bits` on.
fn gsm7_decode(bytes: &[u8], count: usize, skip_bits: usize) -> String {
    let septet = |i: usize| -> u8 {
        let bit = skip_bits + 7 * i;
        let (byte, shift) = (bit / 8, bit % 8);
        let lo = *bytes.get(byte).unwrap_or(&0) as u16;
        let hi = *bytes.get(byte + 1).unwrap_or(&0) as u16;
        (((hi << 8 | lo) >> shift) & 0x7f) as u8
    };
    let mut out = String::new();
    let mut escape = false;
    for i in 0..count {
        let c = septet(i);
        if escape {
            out.push(gsm7_extension(c).unwrap_or(' '));
            escape = false;
        } else if c == 0x1b {
            escape = true;
        } else {
            out.push(GSM7[c as usize]);
        }
    }
    out
}

fn ucs2_decode(bytes: &[u8]) -> String {
    let units: Vec<u16> = bytes
        .chunks_exact(2)
        .map(|c| u16::from_be_bytes([c[0], c[1]]))
        .collect();
    String::from_utf16_lossy(&units)
}

fn semi_octet(b: u8) -> u8 {
    (b & 0x0f) * 10 + (b >> 4)
}

struct Reader<'a> {
    bytes: &'a [u8],
    pos: usize,
}

impl<'a> Reader<'a> {
    fn byte(&mut self) -> Result<u8, DecodeError> {
        let b = *self.bytes.get(self.pos).ok_or(DecodeError("too short"))?;
        self.pos += 1;
        Ok(b)
    }
    fn take(&mut self, n: usize) -> Result<&'a [u8], DecodeError> {
        let s = self
            .bytes
            .get(self.pos..self.pos + n)
            .ok_or(DecodeError("too short"))?;
        self.pos += n;
        Ok(s)
    }
}

fn address(r: &mut Reader) -> Result<String, DecodeError> {
    let digits = r.byte()? as usize;
    let toa = r.byte()?;
    let raw = r.take((digits + 1) / 2)?;
    if (toa >> 4) & 7 == 5 {
        // Alphanumeric: GSM 7-bit packed, `digits` counts semi-octets.
        return Ok(gsm7_decode(raw, digits * 4 / 7, 0));
    }
    let mut s = String::new();
    if (toa >> 4) & 7 == 1 {
        s.push('+');
    }
    for b in raw {
        for d in [b & 0x0f, b >> 4] {
            if s.trim_start_matches('+').len() < digits {
                s.push(match d {
                    0..=9 => (b'0' + d) as char,
                    0x0a => '*',
                    0x0b => '#',
                    _ => continue,
                });
            }
        }
    }
    Ok(s)
}

fn timestamp(raw: &[u8]) -> String {
    let tz = raw[6];
    // Quarters of an hour; bit 3 of the first semi-octet is the sign.
    let quarters = ((tz & 0x07) * 10 + (tz >> 4)) as i32;
    let minutes = quarters * 15;
    format!(
        "20{:02}-{:02}-{:02} {:02}:{:02}:{:02}{}{:02}:{:02}",
        semi_octet(raw[0]),
        semi_octet(raw[1]),
        semi_octet(raw[2]),
        semi_octet(raw[3]),
        semi_octet(raw[4]),
        semi_octet(raw[5]),
        if tz & 0x08 != 0 { '-' } else { '+' },
        minutes / 60,
        minutes % 60
    )
}

/// The concatenation header (IEI 0 or 8) in the user data header, if any.
fn concatenation(udh: &[u8]) -> Option<(u16, u8, u8)> {
    let mut i = 0;
    while i + 2 <= udh.len() {
        let (iei, len) = (udh[i], udh[i + 1] as usize);
        let v = udh.get(i + 2..i + 2 + len)?;
        match (iei, len) {
            (0x00, 3) => return Some((v[0] as u16, v[1], v[2])),
            (0x08, 4) => return Some((u16::from_be_bytes([v[0], v[1]]), v[2], v[3])),
            _ => (),
        }
        i += 2 + len;
    }
    None
}

pub fn decode_deliver(pdu: &[u8]) -> Result<Message, DecodeError> {
    let mut r = Reader { bytes: pdu, pos: 0 };
    let first = r.byte()?;
    if first & 0x03 != 0 {
        return Err(DecodeError("not an SMS-DELIVER"));
    }
    let sender = address(&mut r)?;
    let _pid = r.byte()?;
    let dcs = r.byte()?;
    let time = timestamp(r.take(7)?);
    let udl = r.byte()? as usize;
    let ud = &pdu[r.pos..];
    let has_udh = first & 0x40 != 0;
    let udhl = if has_udh {
        *ud.first().ok_or(DecodeError("no user data header"))? as usize + 1
    } else {
        0
    };
    let part = if has_udh {
        concatenation(ud.get(1..udhl).ok_or(DecodeError("short header"))?)
    } else {
        None
    };
    // The alphabet: general data coding groups (00xx) and message waiting groups.
    let alphabet = match dcs >> 4 {
        0x0..=0x3 => (dcs >> 2) & 3,
        0xf => (dcs >> 2) & 1,
        0xe => 2,
        _ => 0,
    };
    let text = match alphabet {
        2 => ucs2_decode(ud.get(udhl..).unwrap_or(&[])),
        0 => {
            // Septets, after the header padded to a septet boundary.
            let header_septets = (udhl * 8 + 6) / 7;
            gsm7_decode(ud, udl.saturating_sub(header_septets), header_septets * 7)
        }
        _ => String::from_utf8_lossy(ud.get(udhl..udl.min(ud.len())).unwrap_or(&[])).into_owned(),
    };
    Ok(Message {
        sender,
        text,
        time,
        part,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn gsm7_hello() {
        // "hellohello" from the classic TS 23.040 example.
        let pdu = [
            0x04, 0x0b, 0x91, 0x18, 0x19, 0x80, 0x00, 0x00, 0xf0, 0x00, 0x00, 0x32, 0x11, 0x21,
            0x51, 0x05, 0x44, 0x23, 0x0a, 0xe8, 0x32, 0x9b, 0xfd, 0x46, 0x97, 0xd9, 0xec, 0x37,
        ];
        let m = decode_deliver(&pdu).unwrap();
        assert_eq!(m.text, "hellohello");
        assert_eq!(m.sender, "+81910800000");
        assert_eq!(m.time, "2023-11-12 15:50:44+08:00");
    }

    #[test]
    fn ucs2_japanese() {
        let mut pdu = vec![0x04, 0x04, 0x81, 0x21, 0x43, 0x00, 0x08];
        pdu.extend([0x32, 0x11, 0x31, 0x51, 0x22, 0x10, 0x63]);
        let text: Vec<u8> = "認証".encode_utf16().flat_map(|u| u.to_be_bytes()).collect();
        pdu.push(text.len() as u8);
        pdu.extend(&text);
        let m = decode_deliver(&pdu).unwrap();
        assert_eq!(m.text, "認証");
        assert_eq!(m.sender, "1234");
        assert_eq!(m.time, "2023-11-13 15:22:01+09:00");
    }
}
