//! What the buttons do: play sounds, shortlist, copy into a project, show docs and folders.

use crate::app::AppView;
use crate::grid;
use crate::library::AssetSummary;
use crate::state::ShortItem;
use crate::{theme, thumbs, ui};
use gpui_kit::assets::IconName;
use gpui_kit::component::input::{Input, InputEvent, InputState};
use gpui_kit::component::notification::Notification;
use gpui_kit::component::{WindowExt, scroll::ScrollableElement};
use gpui_kit::prelude::*;
use gpui_kit::*;
use std::path::PathBuf;
use std::time::Duration;

/// The preview box inside the inspector, in logical pixels.
const PREVIEW_SIZE: (f32, f32) = (306., 248.);

/// How long the pointer rests on a sound before it plays, so sweeping across a grid stays quiet.
const HOVER_DELAY: Duration = Duration::from_millis(90);

impl AppView {
    pub fn is_playing(&self, asset: &str) -> bool {
        self.player.is_playing(asset)
    }

    /// Hovering a sound plays it; leaving it stops it.
    pub fn audition(&mut self, asset: &str, on: bool, cx: &mut Context<Self>) {
        if on {
            self.player.hover = Some(asset.to_string());
            let id = asset.to_string();
            cx.spawn(async move |this, cx| {
                cx.background_executor().timer(HOVER_DELAY).await;
                this.update(cx, |this, cx| {
                    if this.player.hover.as_deref() == Some(id.as_str()) {
                        this.play(&id, cx);
                    }
                })
            })
            .detach();
        } else if self.player.hover.as_deref() == Some(asset) || self.is_playing(asset) {
            self.player.stop();
            cx.notify();
        }
    }

    pub fn toggle_play(&mut self, asset: &str, cx: &mut Context<Self>) {
        if self.is_playing(asset) {
            self.player.stop();
            cx.notify();
        } else {
            self.play(asset, cx);
        }
    }

    /// Read the sound's file and play it, unless something else was asked for meanwhile.
    pub fn play(&mut self, asset: &str, cx: &mut Context<Self>) {
        self.player.token += 1;
        let token = self.player.token;
        let lib = self.lib.clone();
        let id = asset.to_string();
        cx.spawn(async move |this, cx| {
            let read_id = id.clone();
            let bytes = cx
                .background_executor()
                .spawn(async move { lib.main_file(&read_id) })
                .await;
            this.update(cx, |this, cx| {
                if this.player.token == token
                    && let Ok((_, bytes)) = bytes
                {
                    this.player.start(id, bytes);
                    cx.notify();
                }
            })
        })
        .detach();
    }

    /// Load a model for the live preview. Its thumbnail shows until the first frame is ready.
    pub fn open_model(&mut self, id: String, cx: &mut Context<Self>) {
        if self.view3d.asset.as_deref() == Some(&id) {
            return;
        }
        self.view3d.clear();
        self.view3d.asset = Some(id.clone());
        let lib = self.lib.clone();
        cx.spawn(async move |this, cx| {
            let asset = id.clone();
            let scene = cx
                .background_executor()
                .spawn(async move { lib.model_scene(&asset) })
                .await;
            this.update(cx, |this, cx| {
                if this.view3d.asset.as_deref() != Some(&id) {
                    return;
                }
                match scene {
                    Ok(s) if !s.indices.is_empty() => {
                        let key = {
                            use std::hash::{Hash, Hasher};
                            let mut h = std::hash::DefaultHasher::new();
                            id.hash(&mut h);
                            h.finish()
                        };
                        this.view3d.scene = Some((key, std::sync::Arc::new(s)));
                        this.request_frame();
                    }
                    Ok(_) => this.view3d.failed = true,
                    Err(e) => {
                        eprintln!("autoasset-app: preview of {id}: {e:#}");
                        this.view3d.failed = true;
                    }
                }
                cx.notify();
            })
        })
        .detach();
    }

    fn request_frame(&mut self) {
        let Some((key, scene)) = self.view3d.scene.clone() else {
            return;
        };
        self.view3d.token += 1;
        let (w, h) = PREVIEW_SIZE;
        self.renderer.request(crate::preview::Request {
            key,
            scene,
            camera: self.view3d.camera,
            width: (w * self.scale).round() as u32,
            height: (h * self.scale).round() as u32,
            token: self.view3d.token,
        });
    }

    /// The live 3D preview: drag to orbit, scroll to zoom, double-click to reset.
    pub fn preview_3d(
        &mut self,
        a: &AssetSummary,
        preview: Stateful<Div>,
        cx: &mut Context<Self>,
    ) -> Stateful<Div> {
        let live =
            self.view3d.asset.as_deref() == Some(a.id.as_str()) && self.view3d.image.is_some();
        let body = match self.view3d.image.clone().filter(|_| live) {
            Some(img) => crate::cards::img_el(img)
                .w(px(PREVIEW_SIZE.0))
                .h(px(PREVIEW_SIZE.1))
                .into_any_element(),
            None => match a.thumb.as_deref().and_then(|h| thumbs::full(h, cx)) {
                Some(img) => crate::cards::img_el(img)
                    .size(px(236.))
                    .object_fit(ObjectFit::Contain)
                    .into_any_element(),
                None => div().into_any_element(),
            },
        };
        let hint = div()
            .absolute()
            .left(px(10.))
            .bottom(px(8.))
            .flex()
            .items_center()
            .gap(px(5.))
            .text_size(px(11.))
            .text_color(theme::faint())
            .child(ui::icon(IconName::RotateCcw, 12., theme::faint()))
            .child(if live {
                "Drag to orbit · scroll to zoom"
            } else {
                "Opening the model…"
            });
        preview
            .child(body)
            .when(!self.view3d.failed, |p| p.child(hint))
            .cursor(if self.view3d.drag.is_some() {
                CursorStyle::ClosedHand
            } else {
                CursorStyle::OpenHand
            })
            .on_mouse_down(
                MouseButton::Left,
                cx.listener(|this, e: &MouseDownEvent, _, cx| {
                    if e.click_count == 2 {
                        this.view3d.camera = crate::preview::Camera::default();
                        this.request_frame();
                    }
                    this.view3d.drag = Some(e.position);
                    cx.notify();
                }),
            )
            .on_mouse_move(cx.listener(|this, e: &MouseMoveEvent, _, _| {
                let Some(from) = this.view3d.drag else { return };
                if e.pressed_button != Some(MouseButton::Left) {
                    this.view3d.drag = None;
                    return;
                }
                let d = e.position - from;
                this.view3d.camera.orbit(f32::from(d.x), f32::from(d.y));
                this.view3d.drag = Some(e.position);
                this.request_frame();
            }))
            .on_mouse_up(
                MouseButton::Left,
                cx.listener(|this, _: &MouseUpEvent, _, cx| {
                    this.view3d.drag = None;
                    cx.notify();
                }),
            )
            .on_scroll(cx.listener(|this, e: &ScrollEvent, window, _| {
                let dy = f32::from(e.delta.pixel_delta(window.line_height()).y);
                this.view3d.camera.zoom_by(dy / 40.0);
                this.request_frame();
            }))
    }

    fn short_item(a: &AssetSummary) -> ShortItem {
        ShortItem {
            asset: a.id.clone(),
            name: a.name.clone(),
            pack: a.pack.id.clone().unwrap_or_default(),
            kind: a.kind.clone(),
            thumb: a.thumb.clone(),
        }
    }

    /// "Add to <list>", with a menu of the other lists under the arrow.
    pub fn shortlist_button(&mut self, a: &AssetSummary, cx: &mut Context<Self>) -> Div {
        let item = Self::short_item(a);
        if self.state.shortlists.is_empty() {
            return div().child(
                grid::button("new-list-for", IconName::Bookmark, "New shortlist…", true).on_click(
                    cx.listener(move |this, _, window, cx| {
                        this.ask_new_shortlist(Some(item.clone()), window, cx)
                    }),
                ),
            );
        }
        let t = self.target_list.min(self.state.shortlists.len() - 1);
        let list = &self.state.shortlists[t];
        let inside = list.items.iter().any(|i| i.asset == a.id);
        let label = if inside {
            format!("In {}", list.name)
        } else {
            format!("Add to {}", list.name)
        };
        let add = item.clone();
        let main = grid::button(
            "add-to",
            if inside {
                IconName::Check
            } else {
                IconName::Bookmark
            },
            label,
            true,
        )
        .flex_1()
        .on_click(cx.listener(move |this, _, _, cx| {
            if inside {
                this.state.remove(t, &add.asset);
            } else {
                this.state.add(t, add.clone());
            }
            cx.notify();
        }));
        let arrow = grid::button("list-menu", IconName::ChevronDown, "", true)
            .w(px(38.))
            .px(px(0.))
            .on_click(cx.listener(|this, _, _, cx| {
                this.list_menu = !this.list_menu;
                cx.notify();
            }));
        let mut col = div()
            .flex()
            .flex_col()
            .gap(px(4.))
            .child(div().flex().gap(px(4.)).child(main).child(arrow));
        if self.list_menu {
            let mut menu = div()
                .flex()
                .flex_col()
                .p(px(4.))
                .rounded(px(7.))
                .border_1()
                .border_color(theme::line())
                .bg(theme::raise());
            for (i, l) in self.state.shortlists.iter().enumerate() {
                let item = item.clone();
                menu = menu.child(
                    menu_row(
                        ("pick-list", i),
                        IconName::Bookmark,
                        l.name.clone().into(),
                        i == t,
                    )
                    .on_click(cx.listener(move |this, _, _, cx| {
                        this.target_list = i;
                        this.state.add(i, item.clone());
                        this.list_menu = false;
                        cx.notify();
                    })),
                );
            }
            let item = item.clone();
            menu = menu.child(
                menu_row(
                    ("pick-list", usize::MAX),
                    IconName::Plus,
                    "New shortlist…".into(),
                    false,
                )
                .on_click(cx.listener(move |this, _, window, cx| {
                    this.list_menu = false;
                    this.ask_new_shortlist(Some(item.clone()), window, cx);
                })),
            );
            col = col.child(menu);
        }
        col
    }

    pub fn shortlist_pack(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let Some(p) = self.pack.as_ref() else { return };
        let item = ShortItem {
            asset: p.summary.id.clone(),
            name: p.summary.name.clone(),
            pack: p.summary.id.clone(),
            kind: "pack".into(),
            thumb: p
                .summary
                .preview
                .clone()
                .or_else(|| p.sample_assets.iter().find_map(|s| s.thumb.clone())),
        };
        if self.state.shortlists.is_empty() {
            self.ask_new_shortlist(Some(item), window, cx);
            return;
        }
        let t = self.target_list.min(self.state.shortlists.len() - 1);
        let name = self.state.shortlists[t].name.clone();
        if self.state.add(t, item) {
            window.push_notification(
                Notification::new().message(format!("Added the pack to {name}.")),
                cx,
            );
        }
        cx.notify();
    }

    /// Ask for a name, make the shortlist, and put `item` in it.
    pub fn ask_new_shortlist(
        &mut self,
        item: Option<ShortItem>,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let input = cx.new(|cx| InputState::new(window, cx).placeholder("Dungeon jam"));
        let this = cx.entity().downgrade();
        let create = {
            let input = input.clone();
            let this = this.clone();
            move |window: &mut Window, cx: &mut App| {
                let name = input.read(cx).value().trim().to_string();
                if name.is_empty() {
                    return false;
                }
                let item = item.clone();
                let _ = this.update(cx, |this, cx| {
                    let i = this.state.new_list(name);
                    this.target_list = i;
                    if let Some(item) = item {
                        this.state.add(i, item);
                    }
                    cx.notify();
                });
                window.close_dialog(cx);
                true
            }
        };
        let on_enter = create.clone();
        cx.subscribe_in(&input, window, move |_, _, ev: &InputEvent, window, cx| {
            if let InputEvent::PressEnter { .. } = ev {
                on_enter(window, cx);
            }
        })
        .detach();
        input.update(cx, |i, cx| i.focus(window, cx));
        window.open_dialog(cx, move |dialog, _, _| {
            let create = create.clone();
            dialog
                .title("New shortlist")
                .w(px(380.))
                .child(
                    div()
                        .text_size(px(12.5))
                        .text_color(theme::mute())
                        .mb(px(8.))
                        .child("One per game. Name it after the game."),
                )
                .child(Input::new(&input))
                .footer(
                    div().flex().justify_end().child(
                        grid::button("create-list", IconName::Plus, "Create", true)
                            .h(px(30.))
                            .on_click(move |_, window, cx| {
                                create(window, cx);
                            }),
                    ),
                )
        });
    }

    /// Ask for a folder and copy the selected asset there, with the files it needs.
    pub fn copy_selected_into_project(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let Some(a) = self.grid.as_ref().and_then(|g| g.selected()).cloned() else {
            return;
        };
        self.copy_into_project(vec![a.id], a.name, window, cx);
    }

    pub fn copy_into_project(
        &mut self,
        ids: Vec<String>,
        what: String,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        let pick = cx.prompt_for_paths(PathPromptOptions {
            files: false,
            directories: true,
            multiple: false,
            prompt: Some("Copy here".into()),
        });
        let lib = self.lib.clone();
        let handle = window.window_handle();
        cx.spawn(async move |_, cx| {
            let Ok(Ok(Some(paths))) = pick.await else {
                return;
            };
            let Some(dest) = paths.into_iter().next() else {
                return;
            };
            let shown = dest.clone();
            let result = cx
                .background_executor()
                .spawn(async move {
                    let mut copied = 0usize;
                    for id in &ids {
                        copied += lib.materialize(id, &dest)?.len();
                    }
                    anyhow::Ok(copied)
                })
                .await;
            let msg = match result {
                Ok(n) => format!("Copied {what} into {} ({n} files).", short_path(&shown)),
                Err(e) => format!("Couldn't copy {what}: {e:#}"),
            };
            let _ = handle.update(cx, |_, window, cx| {
                window.push_notification(Notification::new().message(msg), cx)
            });
        })
        .detach();
    }

    /// Show the pack's readme or license text in a dialog.
    pub fn show_doc(&mut self, role: &'static str, window: &mut Window, cx: &mut Context<Self>) {
        let Some(p) = self.pack.clone() else { return };
        let path = if role == "license" {
            p.license_detail.as_ref().and_then(|l| l.file.clone())
        } else {
            p.readme.clone().or_else(|| {
                p.documents
                    .iter()
                    .find(|d| d.role == "doc")
                    .map(|d| d.path.clone())
            })
        };
        let Some(path) = path else { return };
        let lib = self.lib.clone();
        let handle = window.window_handle();
        let pack_id = p.summary.id.clone();
        let title = if role == "license" {
            "License"
        } else {
            "Readme"
        };
        cx.spawn(async move |_, cx| {
            let doc_path = path.clone();
            let text = cx
                .background_executor()
                .spawn(async move { lib.pack_file(&pack_id, &doc_path) })
                .await
                .map(|b| String::from_utf8_lossy(&b).into_owned())
                .unwrap_or_else(|e| format!("Couldn't read {path}: {e:#}"));
            let name = path.rsplit('/').next().unwrap_or(&path).to_string();
            let _ = handle.update(cx, move |_, window, cx| {
                window.open_dialog(cx, move |dialog, _, _| {
                    dialog.title(format!("{title} · {name}")).w(px(640.)).child(
                        div()
                            .max_h(px(520.))
                            .overflow_y_scrollbar()
                            .text_size(px(12.5))
                            .line_height(px(18.))
                            .text_color(theme::mute())
                            .whitespace_normal()
                            .child(text.clone()),
                    )
                })
            });
        })
        .detach();
    }

    /// Open the pack's folder in the file manager. A pack inside a ZIP shows the ZIP.
    pub fn reveal_pack(&mut self, cx: &mut Context<Self>) {
        let Some(loc) = self.pack.as_ref().and_then(|p| p.locations.first()) else {
            return;
        };
        let path = match loc.location.split_once(".zip!") {
            Some((zip, _)) => PathBuf::from(format!("{zip}.zip")),
            None => PathBuf::from(&loc.location),
        };
        cx.reveal_path(&path);
    }

    pub fn open_compare_picker(&mut self, window: &mut Window, cx: &mut Context<Self>) {
        let Some(first) = self.pack.as_ref().map(|p| p.summary.id.clone()) else {
            return;
        };
        crate::pages::compare_picker(self, first, window, cx);
    }
}

fn menu_row(
    id: (&'static str, usize),
    icon: IconName,
    label: SharedString,
    on: bool,
) -> Stateful<Div> {
    div()
        .id(id)
        .flex()
        .items_center()
        .gap(px(8.))
        .h(px(28.))
        .px(px(8.))
        .rounded(px(5.))
        .text_size(px(12.5))
        .cursor_pointer()
        .hover(|s| s.bg(theme::hover()))
        .child(ui::icon(icon, 14., theme::mute()))
        .child(
            div()
                .flex_1()
                .truncate()
                .when(on, |d| d.font_weight(FontWeight::SEMIBOLD))
                .child(label),
        )
}

fn short_path(p: &std::path::Path) -> String {
    let s = p.display().to_string();
    match std::env::var("HOME") {
        Ok(h) if s.starts_with(&h) => format!("~{}", &s[h.len()..]),
        _ => s,
    }
}
