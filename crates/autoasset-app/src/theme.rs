//! The look: neutral dark greys, no tint. Thumbnails carry the colour.

use gpui_kit::component::{Theme, ThemeMode};
use gpui_kit::{App, Hsla, Rgba, SharedString, px, rgb};

pub fn bg() -> Rgba {
    rgb(0x161616)
}
pub fn side() -> Rgba {
    rgb(0x1c1c1c)
}
pub fn raise() -> Rgba {
    rgb(0x1f1f1f)
}
pub fn line() -> Rgba {
    rgb(0x2b2b2b)
}
pub fn line2() -> Rgba {
    rgb(0x242424)
}
pub fn tile() -> Rgba {
    rgb(0x232323)
}
pub fn text() -> Rgba {
    rgb(0xececec)
}
pub fn mute() -> Rgba {
    rgb(0xa3a3a3)
}
pub fn faint() -> Rgba {
    rgb(0x6f6f6f)
}
pub fn hover() -> Rgba {
    rgb(0x262626)
}
pub fn sel() -> Rgba {
    rgb(0xececec)
}
pub fn btn_text() -> Rgba {
    rgb(0x141414)
}

/// Dark mode, with GPUI Kit's component colours pulled onto the same greys.
pub fn init(cx: &mut App) {
    Theme::change(ThemeMode::Dark, None, cx);
    let fonts = cx.text_system().all_font_names();
    let family = ["Adwaita Sans", "Inter", "Noto Sans"]
        .into_iter()
        .find(|f| fonts.iter().any(|n| n == f));
    Theme::update(cx, |t| {
        if let Some(f) = family {
            t.font_family = SharedString::from(f);
        }
        t.font_size = px(13.);
        t.radius = px(7.);
        t.radius_lg = px(9.);
        t.shadow = false;
        let c = |c: Rgba| -> Hsla { c.into() };
        t.background = c(bg());
        t.foreground = c(text());
        t.border = c(line());
        t.input = c(line());
        t.muted = c(tile());
        t.muted_foreground = c(mute());
        t.accent = c(hover());
        t.accent_foreground = c(text());
        t.popover = c(raise());
        t.popover_foreground = c(text());
        t.secondary = c(raise());
        t.secondary_hover = c(hover());
        t.secondary_active = c(line());
        t.secondary_foreground = c(text());
        t.primary = c(sel());
        t.primary_hover = c(rgb(0xffffff));
        t.primary_active = c(rgb(0xd4d4d4));
        t.primary_foreground = c(btn_text());
        t.button_primary = c(sel());
        t.button_primary_hover = c(rgb(0xffffff));
        t.button_primary_active = c(rgb(0xd4d4d4));
        t.button_primary_foreground = c(btn_text());
        t.list_hover = c(hover());
        t.list_active = c(hover());
        t.list_active_border = c(line());
        t.ring = c(rgb(0x5a5a5a));
        t.caret = c(text());
        t.scrollbar = c(rgb(0x00000000));
        t.scrollbar_thumb = c(rgb(0x3a3a3a));
        t.scrollbar_thumb_hover = c(rgb(0x4a4a4a));
    });
}
