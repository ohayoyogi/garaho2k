pub fn parse(input: &str) -> Vec<(String, String)> {
    form_urlencoded::parse(input.as_bytes()).into_owned().collect()
}

#[cfg(test)]
mod tests {
    use super::parse;

    #[test]
    fn decodes_names_and_values() {
        assert_eq!(
            parse("a=1&b=%E3%81%82&spaced+name=a%2Bb+c&symbols=%26%3D"),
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
    fn preserves_order_duplicates_and_empty_values() {
        assert_eq!(
            parse("key=first&&key=second&flag&empty=&=value"),
            [
                ("key", "first"),
                ("key", "second"),
                ("flag", ""),
                ("empty", ""),
                ("", "value"),
            ]
            .map(|(name, value)| (name.to_owned(), value.to_owned()))
        );
        assert!(parse("").is_empty());
    }
}
