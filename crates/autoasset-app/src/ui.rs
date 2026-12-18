//! Small shared pieces: icons, license badges, section headers, formatting.

use crate::theme;
use gpui_kit::assets::IconName;
use gpui_kit::component::Icon;
use gpui_kit::*;

gpui_kit::assets::icon_assets!(pub AppIcons, [
    Layers, Box, Image, Volume2, Music, Type, Search, Shuffle, ChevronRight, ChevronLeft, ChevronDown,
    Bookmark, Play, Pause, Scale, Link, Clock, FileText, Folder, FolderOpen, Copy, RotateCcw, LayoutGrid,
    List, ArrowDownUp, Check, GripVertical, House, Columns2, Plus, X, Film, Package,
]);

/// The app's icons first, then GPUI Kit's component icons.
pub struct Assets;

impl AssetSource for Assets {
    fn load(&self, path: &str) -> Result<Option<std::borrow::Cow<'static, [u8]>>> {
        match AppIcons.load(path)? {
            Some(b) => Ok(Some(b)),
            None => gpui_kit::assets::Assets.load(path),
        }
    }

    fn list(&self, path: &str) -> Result<Vec<SharedString>> {
        let mut v = AppIcons.list(path)?;
        v.extend(gpui_kit::assets::Assets.list(path)?);
        v.sort();
        v.dedup();
        Ok(v)
    }
}

pub fn icon(name: IconName, size: f32, color: impl Into<Hsla>) -> Icon {
    Icon::new(name).size(px(size)).text_color(color.into())
}

/// A small outlined license badge. Unknown licenses get a dashed, fainter look.
pub fn lic(license: Option<&str>, small: bool) -> Div {
    let (label, unknown) = license_label(license);
    let d = div()
        .flex_none()
        .px(px(if small { 4. } else { 5. }))
        .rounded(px(4.))
        .border_1()
        .border_color(theme::line())
        .text_size(px(if small { 9.5 } else { 10.5 }))
        .line_height(px(if small { 15. } else { 17. }))
        .font_weight(FontWeight::SEMIBOLD)
        .whitespace_nowrap()
        .child(label);
    if unknown {
        d.border_dashed().text_color(theme::faint())
    } else {
        d.text_color(theme::mute())
    }
}

/// Short license names for badges: `CC0-1.0` reads as CC0, none as Unknown.
pub fn license_label(license: Option<&str>) -> (SharedString, bool) {
    match license {
        None => ("Unknown".into(), true),
        Some(l) => {
            let short = match l {
                "CC0-1.0" | "Public domain" => "CC0",
                "CC-BY-4.0" | "CC-BY-3.0" => "CC-BY",
                "CC-BY-SA-4.0" | "CC-BY-SA-3.0" => "CC-BY-SA",
                "OFL-1.1" => "OFL",
                other => other,
            };
            (SharedString::from(short.to_string()), false)
        }
    }
}

pub fn dot() -> Div {
    div().px(px(4.)).text_color(theme::faint()).child("·")
}

pub fn section(title: &'static str) -> Div {
    div()
        .flex()
        .items_baseline()
        .gap(px(10.))
        .mb(px(10.))
        .child(
            div()
                .text_size(px(14.))
                .font_weight(FontWeight::SEMIBOLD)
                .child(title),
        )
}

pub fn note(s: impl Into<SharedString>) -> Div {
    div()
        .text_size(px(12.))
        .text_color(theme::faint())
        .child(s.into())
}

pub fn count(n: i64) -> String {
    let s = n.abs().to_string();
    let mut out = String::new();
    for (i, c) in s.chars().enumerate() {
        if i > 0 && (s.len() - i).is_multiple_of(3) {
            out.push(',');
        }
        out.push(c);
    }
    if n < 0 { format!("-{out}") } else { out }
}

/// 135212 → "135k", for tight spots like the search placeholder.
pub fn short_count(n: i64) -> String {
    if n >= 10_000 {
        format!("{}k", n / 1000)
    } else {
        count(n)
    }
}

pub fn bytes(b: i64) -> String {
    let b = b as f64;
    if b >= 1e9 {
        format!("{:.1} GB", b / 1e9)
    } else if b >= 1e7 {
        format!("{:.0} MB", b / 1e6)
    } else if b >= 1e6 {
        format!("{:.1} MB", b / 1e6)
    } else {
        format!("{:.0} KB", (b / 1e3).max(1.))
    }
}

pub fn duration(s: f64) -> String {
    if s < 10. {
        format!("{s:.1} s")
    } else {
        let s = s.round() as i64;
        format!("{}:{:02}", s / 60, s % 60)
    }
}

/// "Today", "Yesterday", a weekday within a week, else "12 Dec" or "2023".
pub fn when(ts: i64) -> String {
    let now = autoasset_core::db::now();
    let days = (now - ts).max(0) / 86_400;
    match days {
        0 => "Today".into(),
        1 => "Yesterday".into(),
        2..=6 => {
            const DAYS: [&str; 7] = [
                "Thursday",
                "Friday",
                "Saturday",
                "Sunday",
                "Monday",
                "Tuesday",
                "Wednesday",
            ];
            DAYS[((ts / 86_400) % 7) as usize].into()
        }
        _ => {
            let (y, m, d) = civil(ts / 86_400);
            let (ny, _, _) = civil(now / 86_400);
            const M: [&str; 12] = [
                "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
            ];
            if y == ny {
                format!("{d} {}", M[m as usize - 1])
            } else {
                y.to_string()
            }
        }
    }
}

/// Days since 1970 to (year, month, day), from Howard Hinnant's algorithm.
fn civil(z: i64) -> (i64, i64, i64) {
    let z = z + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let y = yoe + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    (if m <= 2 { y + 1 } else { y }, m, d)
}

/// A page's top row inside the window's title bar: it drags the window and carries its controls.
pub fn bar(row: Div) -> gpui_kit::component::TitleBar {
    gpui_kit::component::TitleBar::new()
        .h(px(52.))
        .pl(px(0.))
        .bg(crate::theme::bg())
        .border_color(crate::theme::line2())
        .child(row.flex_1().h_full().min_w_0())
}

#[cfg(test)]
mod tests {
    use super::{civil, count, duration, short_count};

    #[test]
    fn formats() {
        assert_eq!(count(135212), "135,212");
        assert_eq!(count(999), "999");
        assert_eq!(short_count(135212), "135k");
        assert_eq!(duration(4.25), "4.2 s");
        assert_eq!(duration(260.0), "4:20");
        assert_eq!(civil(0), (1970, 1, 1));
        assert_eq!(civil(20_440), (2025, 12, 18));
    }
}
