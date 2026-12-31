// SPDX-License-Identifier: MIT OR Apache-2.0
use percent_encoding::percent_decode;
use ruffle_core::swf::{Encoding, SHIFT_JIS, UTF_8};

/// FlashVars use the same code page as the movie's own strings: Shift_JIS for SWF 5 and
/// older with the legacy Shift_JIS setting (the default), UTF-8 otherwise.
pub fn encoding(movie_encoding: &'static Encoding) -> &'static Encoding {
    if movie_encoding == SHIFT_JIS {
        SHIFT_JIS
    } else {
        UTF_8
    }
}

pub fn parse(input: &str, encoding: &'static Encoding) -> Vec<(String, String)> {
    let decode = |component: &str| {
        let component = component.replace('+', " ");
        let bytes = percent_decode(component.as_bytes()).collect::<Vec<_>>();
        encoding.decode_without_bom_handling(&bytes).0.into_owned()
    };
    input
        .split('&')
        .filter(|part| !part.is_empty())
        .map(|part| {
            let (name, value) = part.split_once('=').unwrap_or((part, ""));
            (decode(name), decode(value))
        })
        .collect()
}

#[cfg(test)]
mod tests {
    use super::{SHIFT_JIS, UTF_8, encoding, parse};
    use ruffle_core::swf::WINDOWS_1252;

    #[test]
    fn decodes_names_and_values() {
        assert_eq!(
            parse("a=1&b=%E3%81%82&spaced+name=a%2Bb+c&symbols=%26%3D", UTF_8),
            [
                ("a", "1"),
                ("b", "あ"),
                ("spaced name", "a+b c"),
                ("symbols", "&="),
            ]
            .map(|(name, value)| (name.to_owned(), value.to_owned()))
        );
    }

    #[test]
    fn decodes_shift_jis_names_and_values() {
        assert_eq!(
            parse("%82%A0=%82%A0+%2B", SHIFT_JIS),
            [("あ".to_owned(), "あ +".to_owned())]
        );
    }

    #[test]
    fn replaces_invalid_bytes_and_keeps_malformed_escapes() {
        for encoding in [UTF_8, SHIFT_JIS] {
            assert_eq!(
                parse("%82=%82&literal=%2G", encoding),
                [("�", "�"), ("literal", "%2G")]
                    .map(|(name, value)| (name.to_owned(), value.to_owned()))
            );
        }
    }

    #[test]
    fn follows_the_movie_encoding() {
        assert_eq!(encoding(SHIFT_JIS), SHIFT_JIS);
        assert_eq!(encoding(UTF_8), UTF_8);
        assert_eq!(encoding(WINDOWS_1252), UTF_8);
    }

    #[test]
    fn preserves_order_duplicates_and_empty_values() {
        assert_eq!(
            parse("key=first&&key=second&flag&empty=&=value", UTF_8),
            [
                ("key", "first"),
                ("key", "second"),
                ("flag", ""),
                ("empty", ""),
                ("", "value"),
            ]
            .map(|(name, value)| (name.to_owned(), value.to_owned()))
        );
        assert!(parse("", UTF_8).is_empty());
    }
}
