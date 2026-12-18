//! The home screen: the whole library on one screen. Rediscover first, then every kind side by
//! side, with what's new and the shortlists in a rail on the right.

use crate::app::{AppView, Route};
use crate::cards::{self, PackCard, UiKind};
use crate::library::{Library, Overview, PackSummary};
use crate::{theme, ui};
use autoasset_core::query::PackQuery;
use gpui_kit::assets::IconName;
use gpui_kit::prelude::*;
use gpui_kit::*;
use std::collections::{HashMap, HashSet};

const YEAR: i64 = 365 * 86_400;

pub struct HomeData {
    pub overview: Overview,
    pub columns: Vec<(UiKind, Vec<PackCard>)>,
    pub recent: Vec<PackCard>,
    pub recent_week: usize,
    pub rediscover: Vec<PackCard>,
}

/// Every pack, with which ones are music. Small enough to hold: a big library has a few
/// thousand packs. Kinds, counts and the home screen's lists are worked out from it.
pub struct Packs {
    pub all: Vec<PackSummary>,
    pub music: HashSet<String>,
}

impl Packs {
    pub fn load(lib: &dyn Library) -> anyhow::Result<Packs> {
        let mut all = Vec::new();
        loop {
            let q = PackQuery {
                offset: Some(all.len() as i64),
                limit: Some(5000),
                ..Default::default()
            };
            let page = lib.packs(&q)?.items;
            let n = page.len();
            all.extend(page);
            if n < 5000 {
                break;
            }
        }
        Ok(Packs {
            all,
            music: lib.music_packs()?,
        })
    }

    pub fn counts(&self) -> HashMap<UiKind, i64> {
        UiKind::ALL
            .iter()
            .map(|&k| (k, self.of_kind(k).len() as i64))
            .collect()
    }

    /// Packs of one kind, biggest first. Versions of one pack (same name) show once.
    pub fn of_kind(&self, kind: UiKind) -> Vec<&PackSummary> {
        let mut v: Vec<&PackSummary> = self
            .all
            .iter()
            .filter(|p| kind.holds(p, &self.music))
            .collect();
        v.sort_by_key(|p| std::cmp::Reverse(kind.count_in(p)));
        dedupe(v)
    }
}

/// Keep the first of several packs with the same name (versions or copies of one product).
pub fn dedupe(v: Vec<&PackSummary>) -> Vec<&PackSummary> {
    let mut seen = HashSet::new();
    v.into_iter()
        .filter(|p| seen.insert(p.name.to_lowercase()))
        .collect()
}

impl HomeData {
    /// Everything the home screen shows. Blocking: run it on a background thread.
    pub fn load(
        lib: &dyn Library,
        packs: &Packs,
        opened: &HashMap<String, i64>,
    ) -> anyhow::Result<HomeData> {
        let overview = lib.overview()?;
        let columns = UiKind::ALL
            .iter()
            .map(|&k| {
                let cards = packs
                    .of_kind(k)
                    .into_iter()
                    .take(6)
                    .map(|p| PackCard::load(lib, p.clone(), k))
                    .collect();
                (k, cards)
            })
            .collect();
        let mut added: Vec<&PackSummary> = packs.all.iter().collect();
        added.sort_by_key(|p| std::cmp::Reverse(p.added_at));
        let now = autoasset_core::db::now();
        let recent_week = added
            .iter()
            .filter(|p| now - p.added_at < 7 * 86_400)
            .count();
        let recent = dedupe(added)
            .into_iter()
            .take(8)
            .map(|p| PackCard::load(lib, p.clone(), UiKind::of(p, &packs.music)))
            .collect();
        let rediscover = rediscover(lib, packs, opened);
        Ok(HomeData {
            overview,
            columns,
            recent,
            recent_week,
            rediscover,
        })
    }
}

/// Five packs not opened in a year: a big 3D one, then 2D, music, 2D or 3D, and fonts.
pub fn rediscover(
    lib: &dyn Library,
    packs: &Packs,
    opened: &HashMap<String, i64>,
) -> Vec<PackCard> {
    let now = autoasset_core::db::now();
    let mut pool: Vec<&PackSummary> = packs
        .all
        .iter()
        .filter(|p| p.assets >= 3 && opened.get(&p.id).is_none_or(|t| now - t > YEAR))
        .collect();
    shuffle(&mut pool);
    let wants: [&[UiKind]; 5] = [
        &[UiKind::Model, UiKind::Image],
        &[UiKind::Image],
        &[UiKind::Music, UiKind::Sound],
        &[UiKind::Image, UiKind::Model],
        &[UiKind::Font, UiKind::Sound],
    ];
    let mut out: Vec<PackCard> = Vec::new();
    for want in wants {
        let mut tries = 0;
        'kinds: for &k in want {
            while tries < 12 {
                let Some(i) = pool.iter().position(|p| UiKind::of(p, &packs.music) == k) else {
                    continue 'kinds;
                };
                let p = pool.swap_remove(i);
                if out
                    .iter()
                    .any(|c| c.pack.name.eq_ignore_ascii_case(&p.name))
                {
                    continue;
                }
                tries += 1;
                let card = PackCard::load(lib, p.clone(), k);
                let good = match card.kind {
                    UiKind::Model | UiKind::Image => card.tiles.len() >= 3,
                    UiKind::Sound | UiKind::Music => !card.tracks.is_empty(),
                    UiKind::Font => card.font.is_some(),
                };
                if good {
                    out.push(card);
                    break 'kinds;
                }
            }
        }
    }
    out
}

/// A Fisher-Yates shuffle seeded from the clock; good enough to pick packs to show.
fn shuffle<T>(v: &mut [T]) {
    let mut x = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_nanos() as u64)
        .unwrap_or(1)
        | 1;
    for i in (1..v.len()).rev() {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        v.swap(i, (x % (i as u64 + 1)) as usize);
    }
}

pub fn render(app: &mut AppView, data: &HomeData, cx: &mut Context<AppView>) -> Div {
    let library = data.overview.packs;
    let left = div()
        .id("home-left")
        .flex_1()
        .min_w_0()
        .h_full()
        .overflow_y_scroll()
        .pt(px(16.))
        .pl(px(20.))
        .pr(px(22.))
        .pb(px(20.))
        .child(
            ui::section("Rediscover")
                .child(ui::note("Packs you haven't opened in a year"))
                .child(
                    div()
                        .id("shuffle")
                        .ml_auto()
                        .self_center()
                        .flex()
                        .items_center()
                        .gap(px(5.))
                        .px(px(8.))
                        .py(px(2.))
                        .rounded(px(6.))
                        .border_1()
                        .border_color(theme::line())
                        .text_size(px(12.))
                        .text_color(theme::mute())
                        .cursor_pointer()
                        .hover(|s| s.bg(theme::hover()))
                        .child(ui::icon(IconName::Shuffle, 14., theme::mute()))
                        .child("Shuffle")
                        .on_click(cx.listener(|this, _, _, cx| this.shuffle(cx))),
                ),
        )
        .child(rediscover_block(app, &data.rediscover, cx))
        .child(
            ui::section("Your library")
                .mt(px(20.))
                .child(ui::note(format!(
                    "{} packs · {} assets",
                    ui::count(library),
                    ui::count(data.overview.assets)
                ))),
        )
        .child(columns(app, data, cx));

    let rail = div()
        .w(px(300.))
        .flex_none()
        .h_full()
        .border_l_1()
        .border_color(theme::line())
        .bg(theme::side())
        .pt(px(16.))
        .px(px(16.))
        .child(
            ui::section("Recently added")
                .child(ui::note(format!("{} this week", data.recent_week))),
        )
        .child(
            div()
                .flex()
                .flex_col()
                .children(data.recent.iter().map(|c| mini_row(app, c, true, cx))),
        )
        .child(ui::section("Shortlists").mt(px(16.)))
        .child(app.shortlist_links(cx));

    div().flex().flex_1().min_h_0().child(left).child(rail)
}

fn rediscover_block(app: &mut AppView, cards: &[PackCard], cx: &mut Context<AppView>) -> Div {
    if cards.is_empty() {
        return div()
            .h(px(128.))
            .child(ui::note("Nothing to rediscover yet."));
    }
    let mut it = cards.iter();
    let big = it.next().map(|c| big_card(app, c, true, cx));
    let mut rest = it.map(|c| big_card(app, c, false, cx));
    let mut row = div()
        .flex()
        .gap(px(14.))
        .child(grow(div().min_w_0().children(big), 1.62));
    for _ in 0..2 {
        let col = div()
            .min_w_0()
            .flex()
            .flex_col()
            .gap(px(14.))
            .children(rest.next())
            .children(rest.next());
        row = row.child(grow(col, 1.));
    }
    row
}

/// Share a row by `g`: the big Rediscover card is 1.62 times as wide as the others.
fn grow(mut d: Div, g: f32) -> Div {
    d.style().flex_grow = Some(g);
    d.style().flex_shrink = Some(1.);
    d.style().flex_basis = Some(relative(0.).into());
    d
}

pub fn big_card(
    app: &mut AppView,
    card: &PackCard,
    big: bool,
    cx: &mut Context<AppView>,
) -> Stateful<Div> {
    let sheet_h = if big { 323. } else { 128. };
    let sheet = div()
        .h(px(sheet_h))
        .bg(theme::tile())
        .rounded(px(8.))
        .overflow_hidden();
    let sheet = match card.kind {
        UiKind::Model | UiKind::Image => {
            if big {
                sheet.child(cards::tiles(card, 3, 2, 132., cx))
            } else if card.tiles.len() >= 6 {
                sheet.child(cards::tiles(card, 3, 2, 54., cx))
            } else {
                sheet.child(cards::tiles(card, 3, 1, 72., cx))
            }
        }
        UiKind::Sound | UiKind::Music => {
            let t = card.tracks.first();
            let playing = t.is_some_and(|t| app.is_playing(&t.id));
            sheet
                .flex()
                .flex_col()
                .justify_center()
                .gap(px(10.))
                .px(px(12.))
                .py(px(10.))
                .child(cards::wave(t.and_then(|t| t.thumb.as_deref()), 58., cx))
                .children(t.map(|t| {
                    div()
                        .flex()
                        .items_center()
                        .gap(px(7.))
                        .text_size(px(11.5))
                        .text_color(theme::mute())
                        .child(cards::play_dot(20., playing))
                        .child(div().flex_1().min_w_0().truncate().child(t.name.clone()))
                        .children(t.duration.map(|d| {
                            div()
                                .text_size(px(10.5))
                                .text_color(theme::faint())
                                .child(ui::duration(d))
                        }))
                }))
        }
        UiKind::Font => sheet
            .flex()
            .flex_col()
            .justify_center()
            .px(px(14.))
            .gap(px(8.))
            .child(cards::font_sample(
                card.font.as_deref(),
                26.,
                &card.pack.name,
                cx,
            ))
            .child(
                cards::font_sample(card.font.as_deref(), 15., "ABC abc 0123", cx)
                    .text_color(theme::mute()),
            ),
    };
    let p = &card.pack;
    let desc = p
        .description()
        .map(|s| s.to_string())
        .unwrap_or_else(|| first_words(&p.name, &card.count_line()));
    let added = format!("Added {}", ui::when(p.added_at));
    let id = p.id.clone();
    let audio = card.tracks.first().map(|t| t.id.clone());
    div()
        .id(SharedString::from(format!("rd-{}", p.id)))
        .flex_1()
        .min_w_0()
        .cursor_pointer()
        .child(sheet)
        .child(
            div()
                .pt(px(7.))
                .px(px(2.))
                .child(
                    div()
                        .flex()
                        .items_center()
                        .justify_between()
                        .gap(px(6.))
                        .child(
                            div()
                                .min_w_0()
                                .truncate()
                                .text_size(px(13.))
                                .font_weight(FontWeight::SEMIBOLD)
                                .child(p.name.clone()),
                        )
                        .child(ui::lic(p.license.as_deref(), false)),
                )
                .child(
                    div()
                        .mt(px(2.))
                        .truncate()
                        .text_size(px(12.))
                        .text_color(theme::mute())
                        .child(desc),
                )
                .child(
                    div()
                        .mt(px(3.))
                        .flex()
                        .truncate()
                        .text_size(px(11.5))
                        .text_color(theme::faint())
                        .child(card.count_line())
                        .child(ui::dot())
                        .child(added),
                ),
        )
        .on_hover(cx.listener(move |this, hovered: &bool, _, cx| {
            if let Some(a) = &audio {
                this.audition(a, *hovered, cx);
            }
        }))
        .on_click(
            cx.listener(move |this, _, window, cx| this.go(Route::Pack(id.clone()), window, cx)),
        )
}

/// With no description yet, say what's in it.
fn first_words(_name: &str, count: &str) -> String {
    format!("{count}, no description yet.")
}

fn columns(app: &mut AppView, data: &HomeData, cx: &mut Context<AppView>) -> Div {
    let mut row = div().flex().gap(px(18.));
    for (kind, cards) in &data.columns {
        let kind = *kind;
        let n = app.kind_packs.get(&kind).copied().unwrap_or(0);
        let head = div()
            .id(SharedString::from(format!("col-{}", kind.label())))
            .flex()
            .items_center()
            .gap(px(7.))
            .h(px(28.))
            .mb(px(6.))
            .border_b_1()
            .border_color(theme::line())
            .text_color(theme::mute())
            .cursor_pointer()
            .child(ui::icon(kind.icon(), 15., theme::mute()))
            .child(
                div()
                    .text_color(theme::text())
                    .font_weight(FontWeight::SEMIBOLD)
                    .child(kind.label()),
            )
            .child(
                div()
                    .text_size(px(11.5))
                    .text_color(theme::faint())
                    .child(format!("{} packs", ui::count(n))),
            )
            .child(
                div()
                    .ml_auto()
                    .child(ui::icon(IconName::ChevronRight, 14., theme::faint())),
            )
            .on_click(
                cx.listener(move |this, _, window, cx| this.go(Route::Kind(kind), window, cx)),
            );
        let col = div()
            .flex_1()
            .min_w_0()
            .flex()
            .flex_col()
            .child(head)
            .children(cards.iter().map(|c| mini_row(app, c, false, cx)));
        row = row.child(col);
    }
    row
}

/// One pack as a line: a small thumbnail, the name, and a short fact line.
pub fn mini_row(
    app: &mut AppView,
    card: &PackCard,
    rail: bool,
    cx: &mut Context<AppView>,
) -> Stateful<Div> {
    let p = &card.pack;
    let (tw, th, tile) = if rail {
        (84., 42., 26.)
    } else {
        (66., 42., 21.)
    };
    let track = card.tracks.first();
    let playing = track.is_some_and(|t| app.is_playing(&t.id));
    let mt = div()
        .w(px(tw))
        .h(px(th))
        .flex_none()
        .bg(theme::tile())
        .rounded(px(5.))
        .overflow_hidden();
    let mt = match card.kind {
        UiKind::Model | UiKind::Image => {
            let n = if rail { 3 } else { 2 };
            let size = if rail { tile } else { 30. };
            mt.child(cards::tiles(card, n, 1, size, cx))
        }
        UiKind::Sound | UiKind::Music => mt
            .flex()
            .items_center()
            .gap(px(4.))
            .px(px(5.))
            .child(cards::play_dot(15., playing))
            .child(div().flex_1().min_w_0().child(cards::wave(
                track.and_then(|t| t.thumb.as_deref()),
                24.,
                cx,
            ))),
        UiKind::Font => mt
            .flex()
            .items_center()
            .justify_center()
            .child(cards::font_sample(
                card.font.as_deref(),
                13.,
                first_word(&p.name),
                cx,
            )),
    };
    let (lic, unknown) = ui::license_label(p.license.as_deref());
    let fact = if rail {
        ui::when(p.added_at)
    } else {
        String::new()
    };
    let id = p.id.clone();
    let audio = track.map(|t| t.id.clone());
    let name = div()
        .min_w_0()
        .truncate()
        .text_size(px(12.5))
        .font_weight(FontWeight::MEDIUM)
        .child(p.name.clone());
    let top = if rail {
        div()
            .flex()
            .items_center()
            .justify_between()
            .gap(px(6.))
            .child(name)
            .child(ui::lic(p.license.as_deref(), true))
    } else {
        div().child(name)
    };
    let sub = if rail {
        div()
            .truncate()
            .text_size(px(11.5))
            .text_color(theme::faint())
            .child(format!("{fact} · {}", card.count_line()))
    } else {
        let lt = div().text_size(px(11.)).font_weight(if unknown {
            FontWeight::NORMAL
        } else {
            FontWeight::SEMIBOLD
        });
        let lt = if unknown {
            lt.text_color(theme::faint()).underline()
        } else {
            lt.text_color(theme::mute())
        };
        div()
            .flex()
            .items_center()
            .truncate()
            .text_size(px(11.5))
            .text_color(theme::faint())
            .child(lt.child(lic))
            .child(ui::dot())
            .child(card.count_line())
    };
    div()
        .id(SharedString::from(format!(
            "mr-{}-{}",
            if rail { "r" } else { "c" },
            p.id
        )))
        .flex()
        .items_center()
        .gap(px(9.))
        .h(px(50.))
        .cursor_pointer()
        .rounded(px(5.))
        .child(mt)
        .child(div().flex_1().min_w_0().child(top).child(sub))
        .on_hover(cx.listener(move |this, hovered: &bool, _, cx| {
            if let Some(a) = &audio {
                this.audition(a, *hovered, cx);
            }
        }))
        .on_click(
            cx.listener(move |this, _, window, cx| this.go(Route::Pack(id.clone()), window, cx)),
        )
}

fn first_word(s: &str) -> &str {
    s.split_whitespace().next().unwrap_or(s)
}
