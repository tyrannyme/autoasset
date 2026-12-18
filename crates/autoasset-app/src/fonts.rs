//! Font assets drawn in their own typeface. A font is read from the library on a background
//! thread, handed to GPUI's text system once, and then known by its family name.

use gpui_kit::*;
use std::collections::HashMap;

enum Slot {
    Loading,
    Ready(SharedString),
    Failed,
}

#[derive(Default)]
pub struct Fonts {
    by_asset: HashMap<String, Slot>,
}

impl Global for Fonts {}

/// The family to draw a font asset with, or `None` while it loads (or if it can't be read).
pub fn family(asset: &str, cx: &mut App) -> Option<SharedString> {
    match cx.default_global::<Fonts>().by_asset.get(asset) {
        Some(Slot::Ready(f)) => return Some(f.clone()),
        Some(_) => return None,
        None => {}
    }
    cx.global_mut::<Fonts>()
        .by_asset
        .insert(asset.to_string(), Slot::Loading);
    let lib = crate::library::global(cx);
    let id = asset.to_string();
    cx.spawn(async move |cx| {
        let task_id = id.clone();
        let loaded = cx
            .background_executor()
            .spawn(async move {
                let (_, bytes) = lib.main_file(&task_id).ok()?;
                let family = family_name(&bytes)?;
                Some((family, bytes))
            })
            .await;
        cx.update(|cx| {
            let slot = match loaded {
                Some((family, bytes)) => {
                    match cx
                        .text_system()
                        .add_fonts(vec![std::borrow::Cow::Owned(bytes)])
                    {
                        Ok(()) => Slot::Ready(family.into()),
                        Err(_) => Slot::Failed,
                    }
                }
                None => Slot::Failed,
            };
            cx.global_mut::<Fonts>().by_asset.insert(id, slot);
            cx.refresh_windows();
        });
    })
    .detach();
    None
}

fn family_name(bytes: &[u8]) -> Option<String> {
    let face = ttf_parser::Face::parse(bytes, 0).ok()?;
    let pick = |id: u16| {
        face.names()
            .into_iter()
            .filter(|n| n.name_id == id && n.is_unicode())
            .find_map(|n| n.to_string())
    };
    pick(ttf_parser::name_id::TYPOGRAPHIC_FAMILY).or_else(|| pick(ttf_parser::name_id::FAMILY))
}
