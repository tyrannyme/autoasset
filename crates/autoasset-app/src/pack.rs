//! One pack: what it is, where it came from, its license, and every asset in it.

use crate::app::{AppView, Route};
use crate::cards::UiKind;
use crate::grid;
use crate::library::Pack;
use crate::{theme, ui};
use gpui_kit::assets::IconName;
use gpui_kit::prelude::*;
use gpui_kit::*;

pub fn render(app: &mut AppView, width: f32, cx: &mut Context<AppView>) -> Div {
    let Some(pack) = app.pack.clone() else {
        return div()
            .flex_1()
            .flex()
            .flex_col()
            .child(ui::bar(div()))
            .child(
                div()
                    .flex_1()
                    .flex()
                    .items_center()
                    .justify_center()
                    .child(ui::note("Opening the pack…")),
            );
    };
    let kind = UiKind::of(&pack.summary, &app.packs.music);
    let p = &pack.summary;
    let top = div()
        .flex()
        .items_center()
        .justify_between()
        .px(px(24.))
        .child(
            div()
                .flex()
                .items_center()
                .gap(px(6.))
                .text_size(px(13.5))
                .text_color(theme::mute())
                .child(
                    div()
                        .id("back")
                        .cursor_pointer()
                        .child(ui::icon(IconName::ChevronLeft, 16., theme::mute()))
                        .on_click(cx.listener(|this, _, window, cx| this.back_once(window, cx))),
                )
                .child(
                    div()
                        .id("crumb-kind")
                        .cursor_pointer()
                        .hover(|s| s.text_color(theme::text()))
                        .child(kind.label())
                        .on_click(cx.listener(move |this, _, window, cx| {
                            this.go(Route::Kind(kind), window, cx)
                        })),
                )
                .child(ui::icon(IconName::ChevronRight, 14., theme::faint()))
                .child(
                    div()
                        .text_color(theme::text())
                        .font_weight(FontWeight::SEMIBOLD)
                        .child(p.name.clone()),
                ),
        )
        .child(div().w(px(280.)).child(app.filter_input()));
    let top = ui::bar(top);

    let count = kind.noun(kind.count_in(p));
    let formats = app.grid.as_ref().map(formats_of).unwrap_or_default();
    let mut meta = div()
        .flex()
        .flex_wrap()
        .gap_x(px(16.))
        .gap_y(px(6.))
        .items_center()
        .mt(px(11.))
        .text_size(px(12.5))
        .text_color(theme::mute())
        .child(
            ui::lic(p.license.as_deref(), false)
                .flex()
                .items_center()
                .gap(px(5.))
                .text_size(px(11.5))
                .line_height(px(21.))
                .px(px(7.))
                .text_color(theme::text())
                .child(ui::icon(IconName::Scale, 13., theme::mute())),
        );
    if let Some(origin) = origin(&pack) {
        meta = meta.child(
            div()
                .flex()
                .items_center()
                .gap(px(6.))
                .child(ui::icon(IconName::Link, 13., theme::mute()))
                .child(origin),
        );
    }
    meta = meta
        .child(
            div()
                .flex()
                .items_center()
                .gap(px(6.))
                .child(ui::icon(kind.icon(), 13., theme::mute()))
                .child(format!("{count} · {}", ui::bytes(p.bytes))),
        )
        .children((!formats.is_empty()).then(|| div().child(formats)))
        .child(
            div()
                .flex()
                .items_center()
                .gap(px(6.))
                .child(ui::icon(IconName::Clock, 13., theme::mute()))
                .child(format!("Added {}", ui::when(p.added_at).to_lowercase())),
        );
    let desc = p
        .description()
        .map(str::to_string)
        .unwrap_or_else(|| format!("{count}, no description yet."));
    let has_readme = pack.readme.is_some() || pack.documents.iter().any(|d| d.role == "doc");
    let has_license = pack
        .license_detail
        .as_ref()
        .is_some_and(|l| l.file.is_some());
    let header = div()
        .flex()
        .items_start()
        .justify_between()
        .gap(px(24.))
        .px(px(24.))
        .pt(px(18.))
        .pb(px(14.))
        .child(
            div()
                .min_w_0()
                .flex_1()
                .child(
                    div()
                        .text_size(px(22.))
                        .font_weight(FontWeight::SEMIBOLD)
                        .truncate()
                        .child(p.name.clone()),
                )
                .child(
                    div()
                        .mt(px(3.))
                        .text_size(px(13.5))
                        .text_color(theme::mute())
                        .child(desc),
                )
                .child(meta),
        )
        .child(
            div()
                .flex()
                .flex_none()
                .gap(px(8.))
                .pt(px(2.))
                .when(has_readme, |d| {
                    d.child(
                        small_button("readme", IconName::FileText, "Readme", false).on_click(
                            cx.listener(|this, _, window, cx| this.show_doc("doc", window, cx)),
                        ),
                    )
                })
                .when(has_license, |d| {
                    d.child(
                        small_button("license", IconName::Scale, "License", false).on_click(
                            cx.listener(|this, _, window, cx| this.show_doc("license", window, cx)),
                        ),
                    )
                })
                .child(
                    small_button("reveal", IconName::Folder, "Show in folder", false)
                        .on_click(cx.listener(|this, _, _, cx| this.reveal_pack(cx))),
                )
                .child(
                    small_button("compare", IconName::Columns2, "Compare", false).on_click(
                        cx.listener(|this, _, window, cx| this.open_compare_picker(window, cx)),
                    ),
                )
                .child(
                    small_button("shortlist-pack", IconName::Bookmark, "Shortlist pack", true)
                        .on_click(
                            cx.listener(|this, _, window, cx| this.shortlist_pack(window, cx)),
                        ),
                ),
        );
    let grid_w = width - 340.;
    div()
        .flex_1()
        .min_w_0()
        .flex()
        .flex_col()
        .child(top)
        .child(header)
        .child(grid::toolbar(app, cx))
        .child(
            div()
                .flex_1()
                .min_h_0()
                .flex()
                .child(grid::grid(app, grid_w, cx))
                .child(grid::inspector(app, cx)),
        )
}

fn formats_of(g: &grid::AssetGrid) -> String {
    let mut seen: Vec<String> = Vec::new();
    for a in g.assets.iter().take(2000) {
        for f in &a.formats {
            let f = f.to_uppercase();
            if !seen.contains(&f) {
                seen.push(f);
            }
        }
    }
    seen.truncate(5);
    seen.join(", ")
}

/// The pack's web origin, when it has one.
fn origin(p: &Pack) -> Option<String> {
    let url = p.summary.origin_url.as_deref()?;
    let host = url.split("://").nth(1).unwrap_or(url).split('/').next()?;
    Some(host.trim_start_matches("www.").to_string())
}

pub fn small_button(
    id: &'static str,
    icon: IconName,
    label: &'static str,
    primary: bool,
) -> Stateful<Div> {
    grid::button(id, icon, label, primary).h(px(30.))
}

/// Left navigation for every page but home: the kinds, the shortlists, and the library's size.
pub fn sidebar(app: &mut AppView, cx: &mut Context<AppView>) -> Div {
    let active_kind = match &app.route {
        Route::Kind(k) => Some(*k),
        Route::Pack(_) => app
            .pack
            .as_ref()
            .map(|p| UiKind::of(&p.summary, &app.packs.music)),
        _ => None,
    };
    let nav = |id: &'static str, icon: IconName, label: &'static str, n: Option<i64>, on: bool| {
        div()
            .id(id)
            .flex()
            .items_center()
            .gap(px(9.))
            .h(px(28.))
            .px(px(8.))
            .rounded(px(6.))
            .text_size(px(13.))
            .cursor_pointer()
            .when(on, |d| d.bg(theme::hover()))
            .hover(|s| s.bg(theme::hover()))
            .child(ui::icon(icon, 16., theme::mute()))
            .child(
                div()
                    .flex_1()
                    .text_color(theme::text())
                    .when(on, |d| d.font_weight(FontWeight::SEMIBOLD))
                    .child(label),
            )
            .children(n.map(|n| {
                div()
                    .text_size(px(11.5))
                    .text_color(theme::faint())
                    .child(ui::count(n))
            }))
    };
    let mut kinds = div().flex().flex_col().gap(px(1.)).mb(px(14.)).child(
        nav("nav-home", IconName::House, "Home", None, false)
            .on_click(cx.listener(|this, _, window, cx| this.go(Route::Home, window, cx))),
    );
    for k in UiKind::ALL {
        let n = app.kind_packs.get(&k).copied();
        kinds = kinds.child(
            nav(nav_id(k), k.icon(), k.label(), n, active_kind == Some(k)).on_click(
                cx.listener(move |this, _, window, cx| this.go(Route::Kind(k), window, cx)),
            ),
        );
    }
    let (packs, assets) = app
        .home
        .as_ref()
        .map(|h| (h.overview.packs, h.overview.assets))
        .unwrap_or((0, 0));
    div()
        .w(px(212.))
        .flex_none()
        .h_full()
        .bg(theme::side())
        .border_r_1()
        .border_color(theme::line())
        .flex()
        .flex_col()
        .px(px(10.))
        .py(px(12.))
        .child(
            div()
                .id("side-brand")
                .flex()
                .items_center()
                .gap(px(8.))
                .px(px(8.))
                .pt(px(4.))
                .pb(px(14.))
                .text_size(px(13.5))
                .font_weight(FontWeight::BOLD)
                .cursor_pointer()
                .child(ui::icon(IconName::Layers, 18., theme::text()))
                .child("Autoasset")
                .on_click(cx.listener(|this, _, window, cx| this.go(Route::Home, window, cx))),
        )
        .child(kinds)
        .child(
            div()
                .flex()
                .justify_between()
                .items_center()
                .px(px(8.))
                .pb(px(4.))
                .text_size(px(11.))
                .font_weight(FontWeight::SEMIBOLD)
                .text_color(theme::faint())
                .child("SHORTLISTS")
                .child(
                    div()
                        .id("new-list")
                        .cursor_pointer()
                        .child(ui::icon(IconName::Plus, 14., theme::faint()))
                        .on_click(cx.listener(|this, _, window, cx| {
                            this.ask_new_shortlist(None, window, cx)
                        })),
                ),
        )
        .child(div().px(px(8.)).child(app.shortlist_links(cx)))
        .child(
            div()
                .mt_auto()
                .pt(px(10.))
                .px(px(8.))
                .border_t_1()
                .border_color(theme::line())
                .text_size(px(11.5))
                .text_color(theme::mute())
                .child(format!(
                    "{} packs · {} assets",
                    ui::count(packs),
                    ui::count(assets)
                ))
                .child(
                    div()
                        .mt(px(4.))
                        .flex()
                        .items_center()
                        .gap(px(5.))
                        .text_color(theme::faint())
                        .child(ui::icon(IconName::Check, 12., theme::faint()))
                        .child(app.status_line()),
                ),
        )
}

fn nav_id(k: UiKind) -> &'static str {
    match k {
        UiKind::Model => "nav-3d",
        UiKind::Image => "nav-2d",
        UiKind::Sound => "nav-sound",
        UiKind::Music => "nav-music",
        UiKind::Font => "nav-fonts",
    }
}
