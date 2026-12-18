//! A first, deterministic license call from a pack's license and readme files.
//! AI or people can override it through the annotation layer.

/// Strip HTML tags and collapse whitespace.
pub fn plain_text(raw: &[u8], ext: &str) -> String {
    let s = String::from_utf8_lossy(raw);
    let s = if matches!(ext, "html" | "htm") {
        let mut out = String::with_capacity(s.len());
        let mut in_tag = false;
        for c in s.chars() {
            match c {
                '<' => in_tag = true,
                '>' if in_tag => {
                    in_tag = false;
                    out.push(' ');
                }
                c if !in_tag => out.push(c),
                _ => {}
            }
        }
        out.replace("&nbsp;", " ").replace("&amp;", "&")
    } else if ext == "rtf" {
        s.split(['{', '}'])
            .filter(|p| !p.starts_with('\\'))
            .collect::<Vec<_>>()
            .join(" ")
    } else {
        s.into_owned()
    };
    s.split_whitespace().collect::<Vec<_>>().join(" ")
}

/// Name the license a text describes, if it is a well-known one.
pub fn identify(text: &str) -> Option<&'static str> {
    let t = text.to_lowercase();
    let has = |k: &str| t.contains(k);
    if has("cc0")
        || has("creative commons zero")
        || has("publicdomain/zero")
        || has("public domain dedication")
    {
        return Some("CC0-1.0");
    }
    if has("creativecommons.org/licenses/by-nc-sa") || has("cc by-nc-sa") || has("cc-by-nc-sa") {
        return Some("CC-BY-NC-SA");
    }
    if has("creativecommons.org/licenses/by-nc")
        || has("cc by-nc")
        || has("cc-by-nc")
        || has("attribution-noncommercial")
    {
        return Some("CC-BY-NC");
    }
    if has("creativecommons.org/licenses/by-sa")
        || has("cc by-sa")
        || has("cc-by-sa")
        || has("attribution-sharealike")
    {
        return Some("CC-BY-SA");
    }
    if has("creativecommons.org/licenses/by/")
        || has("cc by 4")
        || has("cc-by 4")
        || has("cc by 3")
        || has("cc-by 3")
        || has("cc-by")
        || has("creative commons attribution")
    {
        return Some("CC-BY");
    }
    if has("sil open font license") || has("open font license") || has("scripts.sil.org/ofl") {
        return Some("OFL-1.1");
    }
    if has("public domain") {
        return Some("Public domain");
    }
    if has("permission is hereby granted, free of charge") {
        return Some("MIT");
    }
    if has("apache license") {
        return Some("Apache-2.0");
    }
    if has("gnu general public license") {
        return Some("GPL");
    }
    if has("unity asset store") && (has("eula") || has("end user license")) {
        return Some("Unity Asset Store EULA");
    }
    if has("royalty-free") || has("royalty free") {
        return Some("Royalty-free (custom terms)");
    }
    if has("commercial")
        && (has("you can use") || has("you may use") || has("allowed") || has("permitted"))
    {
        return Some("Custom (commercial use allowed)");
    }
    if has("license") || has("licence") || has("terms") {
        return Some("Custom");
    }
    None
}

/// A short excerpt around the most telling phrase, for showing as evidence.
pub fn excerpt(text: &str, max: usize) -> String {
    let lower = text.to_lowercase();
    let keys = [
        "cc0",
        "creative commons",
        "public domain",
        "royalty",
        "commercial",
        "license",
        "licence",
        "permission",
    ];
    let start = keys.iter().filter_map(|k| lower.find(k)).min().unwrap_or(0);
    // Back up to a char boundary a little before the key phrase.
    let mut s = start.saturating_sub(80);
    while s > 0 && !text.is_char_boundary(s) {
        s -= 1;
    }
    let mut e = (s + max).min(text.len());
    while e < text.len() && !text.is_char_boundary(e) {
        e += 1;
    }
    let mut out = text[s..e].trim().to_string();
    if s > 0 {
        out.insert(0, '…');
    }
    if e < text.len() {
        out.push('…');
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn ids() {
        assert_eq!(
            identify("License: (Creative Commons Zero, CC0)"),
            Some("CC0-1.0")
        );
        assert_eq!(identify("Licensed under CC BY 4.0"), Some("CC-BY"));
        assert_eq!(identify("hello"), None);
        assert_eq!(
            plain_text(b"<p>Hi&nbsp;<b>there</b></p>", "html"),
            "Hi there"
        );
    }
}
