//! Thumbnails, fetched in batches and decoded off the UI thread.
//!
//! Views ask with [`get`] while they render. A miss queues the hash; worker threads fetch a batch
//! from the library, decode the WebP to BGRA and wake the UI, which renders again and finds it.
//! Requests that sit in the queue for a while are dropped, so a fast scroll doesn't decode
//! thousands of thumbnails nobody sees; a view still on screen simply asks again.

use crate::library::{Hash, Library, parse_hash};
use futures::StreamExt;
use futures::channel::mpsc;
use gpui_kit::{App, Global, RenderImage, Window};
use image::RgbaImage;
use parking_lot::{Condvar, Mutex};
use std::collections::HashMap;
use std::sync::Arc;
use std::time::{Duration, Instant};

/// Longest side kept in memory. Grid cells are about 110 px; the big Rediscover tile 132 px.
const MAX_SIDE: u32 = 192;
/// Thumbnails kept decoded. At most 192×192×4 bytes each.
const KEEP: usize = 2500;
const STALE: Duration = Duration::from_millis(1500);
const BATCH: usize = 48;

/// How a thumbnail is drawn. Waveforms are recoloured to the UI's grey; the core draws them blue.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum Look {
    Color,
    Wave,
    /// As stored, not downscaled: the inspector's big preview.
    Full,
}

type Key = (Hash, Look);

enum Slot {
    Pending,
    Ready(Arc<RenderImage>, u64),
    Missing,
}

#[derive(Default)]
struct Queue {
    wanted: Vec<(Key, Instant)>,
}

enum Outcome {
    Ready(Arc<RenderImage>),
    Missing,
    /// Asked for too long ago: forget it, so a view that still shows it asks again.
    Dropped,
}

struct Shared {
    queue: Mutex<Queue>,
    wake: Condvar,
    done: Mutex<Vec<(Key, Outcome)>>,
}

pub struct Thumbs {
    shared: Arc<Shared>,
    slots: HashMap<Key, Slot>,
    clock: u64,
    evicted: Vec<Arc<RenderImage>>,
}

impl Global for Thumbs {}

pub fn init(lib: Arc<dyn Library>, cx: &mut App) {
    let shared = Arc::new(Shared {
        queue: Mutex::default(),
        wake: Condvar::new(),
        done: Mutex::default(),
    });
    let (tx, mut rx) = mpsc::unbounded::<()>();
    let threads = std::thread::available_parallelism()
        .map(|n| n.get())
        .unwrap_or(4)
        .clamp(2, 6);
    for _ in 0..threads {
        let shared = shared.clone();
        let lib = lib.clone();
        let tx = tx.clone();
        std::thread::Builder::new()
            .name("thumbs".into())
            .spawn(move || worker(shared, lib, tx))
            .expect("thumbnail thread");
    }
    cx.set_global(Thumbs {
        shared,
        slots: HashMap::new(),
        clock: 0,
        evicted: Vec::new(),
    });
    cx.spawn(async move |cx| {
        while rx.next().await.is_some() {
            // Coalesce a burst of wake-ups into one redraw.
            while rx.try_recv().is_ok() {}
            cx.update(|cx| {
                let t = cx.global_mut::<Thumbs>();
                let done = std::mem::take(&mut *t.shared.done.lock());
                let clock = t.clock;
                for (h, outcome) in done {
                    match outcome {
                        Outcome::Ready(img) => _ = t.slots.insert(h, Slot::Ready(img, clock)),
                        Outcome::Missing => _ = t.slots.insert(h, Slot::Missing),
                        Outcome::Dropped => _ = t.slots.remove(&h),
                    }
                }
                t.trim();
                cx.refresh_windows();
            });
        }
    })
    .detach();
}

fn worker(shared: Arc<Shared>, lib: Arc<dyn Library>, tx: mpsc::UnboundedSender<()>) {
    loop {
        let (batch, stale) = {
            let mut q = shared.queue.lock();
            while q.wanted.is_empty() {
                shared.wake.wait(&mut q);
            }
            let now = Instant::now();
            let mut stale = Vec::new();
            q.wanted.retain(|(h, t)| {
                let keep = now.duration_since(*t) < STALE;
                if !keep {
                    stale.push(*h);
                }
                keep
            });
            // Newest first: what was asked for last is what's on screen now.
            let n = q.wanted.len().min(BATCH);
            let start = q.wanted.len() - n;
            let batch: Vec<Key> = q.wanted.drain(start..).map(|w| w.0).collect();
            (batch, stale)
        };
        let mut results: Vec<(Key, Outcome)> = Vec::with_capacity(batch.len() + stale.len());
        results.extend(stale.into_iter().map(|h| (h, Outcome::Dropped)));
        if !batch.is_empty() {
            let hashes: Vec<Hash> = batch.iter().map(|k| k.0).collect();
            let got: HashMap<Hash, Vec<u8>> = lib
                .thumbs(&hashes)
                .unwrap_or_default()
                .into_iter()
                .collect();
            for h in batch {
                let outcome = match got.get(&h.0).and_then(|b| decode(b, h.1)) {
                    Some(img) => Outcome::Ready(Arc::new(img)),
                    None => Outcome::Missing,
                };
                results.push((h, outcome));
            }
        }
        if results.is_empty() {
            continue;
        }
        shared.done.lock().extend(results);
        if tx.unbounded_send(()).is_err() {
            return;
        }
    }
}

fn decode(bytes: &[u8], look: Look) -> Option<RenderImage> {
    let img = image::load_from_memory_with_format(bytes, image::ImageFormat::WebP).ok()?;
    if look == Look::Wave {
        // Keep the full width: it's stretched to fit its box.
        let mut img = img.to_rgba8();
        for p in img.pixels_mut() {
            p.0 = [163, 163, 163, p.0[3]];
        }
        return Some(to_render_image(img));
    }
    let img = trim(img.to_rgba8());
    let (w, h) = img.dimensions();
    let side = w.max(h);
    if look == Look::Color && side > MAX_SIDE {
        let (w, h) = ((w * MAX_SIDE / side).max(1), (h * MAX_SIDE / side).max(1));
        let img = image::imageops::resize(&img, w, h, image::imageops::FilterType::Triangle);
        return Some(to_render_image(img));
    }
    let target = if look == Look::Full {
        256
    } else {
        MAX_SIDE / 2
    };
    Some(to_render_image(upscale(img, target)))
}

/// Crop transparent borders, so a small sprite on a big empty canvas fills its tile.
fn trim(img: RgbaImage) -> RgbaImage {
    let (w, h) = img.dimensions();
    let (mut x0, mut y0, mut x1, mut y1) = (w, h, 0, 0);
    for (x, y, p) in img.enumerate_pixels() {
        if p.0[3] > 8 {
            x0 = x0.min(x);
            y0 = y0.min(y);
            x1 = x1.max(x + 1);
            y1 = y1.max(y + 1);
        }
    }
    if x1 <= x0 || y1 <= y0 {
        return img;
    }
    let (cw, ch) = (x1 - x0, y1 - y0);
    // Only worth it when the border is a real part of the image.
    if cw * 10 > w * 8 && ch * 10 > h * 8 {
        return img;
    }
    let m = (cw.max(ch) / 16).max(1);
    let (x0, y0) = (x0.saturating_sub(m), y0.saturating_sub(m));
    let (x1, y1) = ((x1 + m).min(w), (y1 + m).min(h));
    image::imageops::crop_imm(&img, x0, y0, x1 - x0, y1 - y0).to_image()
}

/// Scale small images up by a whole factor with nearest-neighbour, so pixel art stays crisp
/// when the tile stretches it.
fn upscale(img: RgbaImage, target: u32) -> RgbaImage {
    let side = img.width().max(img.height()).max(1);
    let k = (target / side).min(16);
    if k < 2 {
        return img;
    }
    image::imageops::resize(
        &img,
        img.width() * k,
        img.height() * k,
        image::imageops::FilterType::Nearest,
    )
}

/// GPUI wants BGRA.
pub fn to_render_image(mut img: RgbaImage) -> RenderImage {
    for px in img.pixels_mut() {
        px.0.swap(0, 2);
    }
    RenderImage::new(smallvec::smallvec![image::Frame::new(img)])
}

impl Thumbs {
    fn trim(&mut self) {
        let ready = self
            .slots
            .values()
            .filter(|s| matches!(s, Slot::Ready(..)))
            .count();
        if ready <= KEEP {
            return;
        }
        let mut ages: Vec<(u64, Key)> = self
            .slots
            .iter()
            .filter_map(|(h, s)| match s {
                Slot::Ready(_, t) => Some((*t, *h)),
                _ => None,
            })
            .collect();
        ages.sort_unstable_by_key(|a| a.0);
        for (_, h) in ages.into_iter().take(ready - KEEP * 4 / 5) {
            if let Some(Slot::Ready(img, _)) = self.slots.remove(&h) {
                self.evicted.push(img);
            }
        }
    }
}

/// The decoded thumbnail for a hex hash, or `None` while it loads (or if there is none).
pub fn get(hex: &str, cx: &mut App) -> Option<Arc<RenderImage>> {
    get_key((parse_hash(hex)?, Look::Color), cx)
}

/// A waveform thumbnail in the UI's grey.
pub fn wave(hex: &str, cx: &mut App) -> Option<Arc<RenderImage>> {
    get_key((parse_hash(hex)?, Look::Wave), cx)
}

/// The thumbnail at the size it was stored.
pub fn full(hex: &str, cx: &mut App) -> Option<Arc<RenderImage>> {
    get_key((parse_hash(hex)?, Look::Full), cx)
}

fn get_key(h: Key, cx: &mut App) -> Option<Arc<RenderImage>> {
    let t = cx.global_mut::<Thumbs>();
    let clock = t.clock;
    match t.slots.get_mut(&h) {
        Some(Slot::Ready(img, used)) => {
            *used = clock;
            return Some(img.clone());
        }
        Some(Slot::Missing) => return None,
        Some(Slot::Pending) => {}
        None => {
            t.slots.insert(h, Slot::Pending);
        }
    }
    let mut q = t.shared.queue.lock();
    let now = Instant::now();
    if let Some(w) = q.wanted.iter_mut().rev().find(|w| w.0 == h) {
        w.1 = now;
    } else {
        q.wanted.push((h, now));
        t.shared.wake.notify_one();
    }
    None
}

/// Call once per frame from the root view: advances the use clock and frees evicted images.
pub fn end_frame(window: &mut Window, cx: &mut App) {
    let t = cx.global_mut::<Thumbs>();
    t.clock += 1;
    for img in std::mem::take(&mut t.evicted) {
        let _ = window.drop_image(img);
    }
}
