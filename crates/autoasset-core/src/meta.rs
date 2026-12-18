//! Metadata from file contents: image size, audio length, model statistics.

use crate::classify::Kind;
use serde::{Deserialize, Serialize};
use std::io::Cursor;

#[derive(Debug, Default, Clone, Serialize, Deserialize)]
pub struct Meta {
    #[serde(skip_serializing_if = "Option::is_none")]
    pub width: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub height: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub duration: Option<f64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub sample_rate: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub channels: Option<u32>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub model: Option<autoasset_render::ModelInfo>,
    /// Anything else worth keeping (font family, blend version), as JSON.
    #[serde(skip_serializing_if = "Option::is_none")]
    pub extra: Option<serde_json::Value>,
}

pub fn extract(
    kind: Kind,
    ext: &str,
    bytes: &[u8],
    resolver: &dyn autoasset_render::Resolver,
) -> anyhow::Result<Meta> {
    let mut m = Meta::default();
    match kind {
        Kind::Image => {
            if ext == "svg" {
                return Ok(m);
            }
            if let Ok(s) = imagesize::blob_size(bytes) {
                m.width = Some(s.width as u32);
                m.height = Some(s.height as u32);
            }
        }
        Kind::Audio => audio(ext, bytes, &mut m),
        Kind::Model => {
            if ext == "blend" {
                // Blender files need Blender; keep the version from the header.
                if bytes.len() > 12 && &bytes[..7] == b"BLENDER" {
                    let v = String::from_utf8_lossy(&bytes[9..12]).to_string();
                    m.extra = Some(serde_json::json!({ "blender_version": v }));
                }
                return Ok(m);
            }
            if let Some(f) = autoasset_render::ModelFormat::from_ext(ext) {
                m.model = Some(autoasset_render::inspect(f, bytes, resolver)?);
            }
        }
        _ => {}
    }
    Ok(m)
}

fn audio(ext: &str, bytes: &[u8], m: &mut Meta) {
    if ext == "wav"
        && let Some((rate, ch, secs)) = wav_header(bytes)
    {
        m.sample_rate = Some(rate);
        m.channels = Some(ch);
        m.duration = Some(secs);
        return;
    }
    if matches!(
        ext,
        "ogg" | "mp3" | "flac" | "wav" | "aif" | "aiff" | "opus"
    ) {
        let _ = symphonia_probe(ext, bytes, m);
    }
}

/// Parse a RIFF/WAVE header: (sample rate, channels, seconds).
pub fn wav_header(b: &[u8]) -> Option<(u32, u32, f64)> {
    if b.len() < 12 || &b[..4] != b"RIFF" || &b[8..12] != b"WAVE" {
        return None;
    }
    let mut i = 12;
    let (mut rate, mut ch, mut block) = (0u32, 0u32, 0u32);
    while i + 8 <= b.len() {
        let id = &b[i..i + 4];
        let len = u32::from_le_bytes(b[i + 4..i + 8].try_into().ok()?) as usize;
        let body = i + 8;
        if id == b"fmt " && body + 16 <= b.len() {
            ch = u16::from_le_bytes([b[body + 2], b[body + 3]]) as u32;
            rate = u32::from_le_bytes(b[body + 4..body + 8].try_into().ok()?);
            block = u16::from_le_bytes([b[body + 12], b[body + 13]]) as u32;
        } else if id == b"data" {
            if rate == 0 || block == 0 {
                return None;
            }
            let len = len.min(b.len().saturating_sub(body));
            return Some((rate, ch, len as f64 / block as f64 / rate as f64));
        }
        i = body + len + (len & 1);
    }
    None
}

fn symphonia_probe(ext: &str, bytes: &[u8], m: &mut Meta) -> anyhow::Result<()> {
    use symphonia::core::formats::probe::Hint;
    use symphonia::core::formats::{FormatOptions, TrackType};
    use symphonia::core::io::MediaSourceStream;
    use symphonia::core::meta::MetadataOptions;
    let mss = MediaSourceStream::new(Box::new(Cursor::new(bytes.to_vec())), Default::default());
    let mut hint = Hint::new();
    hint.with_extension(ext);
    let mut format = symphonia::default::get_probe().probe(
        &hint,
        mss,
        FormatOptions::default(),
        MetadataOptions::default(),
    )?;
    let track = format
        .default_track(TrackType::Audio)
        .ok_or_else(|| anyhow::anyhow!("no audio track"))?;
    let params = track.codec_params.as_ref().and_then(|p| p.audio()).cloned();
    let rate = params.as_ref().and_then(|p| p.sample_rate);
    m.sample_rate = rate;
    m.channels = params
        .as_ref()
        .and_then(|p| p.channels.as_ref())
        .map(|c| c.count() as u32);
    let frames = track.num_frames.or_else(|| track.duration.map(|d| d.get()));
    if let (Some(n), Some(tb)) = (frames, track.time_base) {
        m.duration = Some(n as f64 * tb.numer.get() as f64 / tb.denom.get() as f64);
    } else if let (Some(n), Some(r)) = (frames, rate) {
        m.duration = Some(n as f64 / r as f64);
    } else if let Some(r) = rate {
        // No frame count in the headers (some MP3s): count packets.
        let tid = track.id;
        let mut total = 0u64;
        while let Ok(Some(p)) = format.next_packet() {
            if p.track_id == tid {
                total += p.dur.get();
            }
        }
        if total > 0 {
            m.duration = Some(total as f64 / r as f64);
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn wav() {
        let mut b = Vec::new();
        b.extend_from_slice(b"RIFF\0\0\0\0WAVEfmt ");
        b.extend_from_slice(&16u32.to_le_bytes());
        b.extend_from_slice(&1u16.to_le_bytes()); // pcm
        b.extend_from_slice(&2u16.to_le_bytes()); // channels
        b.extend_from_slice(&44100u32.to_le_bytes());
        b.extend_from_slice(&(44100u32 * 4).to_le_bytes());
        b.extend_from_slice(&4u16.to_le_bytes());
        b.extend_from_slice(&16u16.to_le_bytes());
        b.extend_from_slice(b"data");
        b.extend_from_slice(&(44100u32 * 4).to_le_bytes());
        b.resize(b.len() + 44100 * 4, 0);
        let (r, c, s) = wav_header(&b).unwrap();
        assert_eq!((r, c), (44100, 2));
        assert!((s - 1.0).abs() < 1e-9);
    }
}
