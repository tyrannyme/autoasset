//! Sound auditioning: one sound at a time, started by hovering or by the arrow keys.
//!
//! Playback runs on its own thread, which owns the output device. The UI hands it decoded-ready
//! bytes and learns when a sound ends through a wake channel, so the play buttons stay honest.
//! Without the `sound` feature the player keeps its state but stays silent.

use futures::channel::mpsc::UnboundedSender;
use parking_lot::Mutex;
use std::sync::Arc;
use std::sync::mpsc::{Sender, channel};

enum Cmd {
    Play { id: String, bytes: Vec<u8> },
    Stop,
}

pub struct Player {
    now: Arc<Mutex<Option<String>>>,
    tx: Sender<Cmd>,
    /// The sound the pointer rests on, waiting out the hover delay.
    pub hover: Option<String>,
    /// Bumped on every request, so a slow file read can't start a sound that's no longer wanted.
    pub token: u64,
}

impl Player {
    pub fn new(wake: UnboundedSender<()>) -> Self {
        let now = Arc::new(Mutex::new(None));
        let (tx, rx) = channel::<Cmd>();
        let shared = now.clone();
        std::thread::Builder::new()
            .name("audio".into())
            .spawn(move || backend::run(rx, shared, wake))
            .expect("audio thread");
        Self {
            now,
            tx,
            hover: None,
            token: 0,
        }
    }

    pub fn is_playing(&self, id: &str) -> bool {
        self.now.lock().as_deref() == Some(id)
    }

    pub fn start(&mut self, id: String, bytes: Vec<u8>) {
        *self.now.lock() = Some(id.clone());
        let _ = self.tx.send(Cmd::Play { id, bytes });
    }

    pub fn stop(&mut self) {
        self.token += 1;
        self.hover = None;
        *self.now.lock() = None;
        let _ = self.tx.send(Cmd::Stop);
    }
}

#[cfg(feature = "sound")]
mod backend {
    use super::Cmd;
    use futures::channel::mpsc::UnboundedSender;
    use parking_lot::Mutex;
    use std::io::Cursor;
    use std::sync::Arc;
    use std::sync::mpsc::{Receiver, RecvTimeoutError};
    use std::time::{Duration, Instant};

    /// The output device is opened for the first sound and released after a while of silence,
    /// so an idle app holds no audio stream.
    const IDLE: Duration = Duration::from_secs(30);

    pub fn run(rx: Receiver<Cmd>, now: Arc<Mutex<Option<String>>>, wake: UnboundedSender<()>) {
        let mut device: Option<rodio::MixerDeviceSink> = None;
        let mut quiet_since = Instant::now();
        let mut player: Option<(String, rodio::Player)> = None;
        loop {
            match rx.recv_timeout(Duration::from_millis(50)) {
                Ok(Cmd::Play { id, bytes }) => {
                    if let Some((_, p)) = player.take() {
                        p.stop();
                    }
                    if device.is_none() {
                        device = rodio::DeviceSinkBuilder::open_default_sink()
                            .ok()
                            .map(|mut d| {
                                // Closing it when idle is on purpose.
                                d.log_on_drop(false);
                                d
                            });
                    }
                    let (Some(d), Ok(source)) = (
                        device.as_ref(),
                        rodio::Decoder::try_from(Cursor::new(bytes)),
                    ) else {
                        finished(&now, &id, &wake);
                        continue;
                    };
                    let p = rodio::Player::connect_new(d.mixer());
                    p.append(source);
                    player = Some((id, p));
                }
                Ok(Cmd::Stop) => {
                    if let Some((_, p)) = player.take() {
                        p.stop();
                        quiet_since = Instant::now();
                    }
                }
                Err(RecvTimeoutError::Timeout) => {
                    if player.as_ref().is_some_and(|(_, p)| p.empty()) {
                        let (id, _) = player.take().expect("checked");
                        finished(&now, &id, &wake);
                        quiet_since = Instant::now();
                    }
                    if player.is_none() && device.is_some() && quiet_since.elapsed() > IDLE {
                        device = None;
                    }
                }
                Err(RecvTimeoutError::Disconnected) => return,
            }
        }
    }

    fn finished(now: &Mutex<Option<String>>, id: &str, wake: &UnboundedSender<()>) {
        let mut n = now.lock();
        if n.as_deref() == Some(id) {
            *n = None;
            let _ = wake.unbounded_send(());
        }
    }
}

#[cfg(not(feature = "sound"))]
mod backend {
    use super::Cmd;
    use futures::channel::mpsc::UnboundedSender;
    use parking_lot::Mutex;
    use std::sync::Arc;
    use std::sync::mpsc::Receiver;

    /// Silent: a "played" sound ends at once.
    pub fn run(rx: Receiver<Cmd>, now: Arc<Mutex<Option<String>>>, wake: UnboundedSender<()>) {
        while let Ok(cmd) = rx.recv() {
            if let Cmd::Play { id, .. } = cmd {
                std::thread::sleep(std::time::Duration::from_millis(600));
                let mut n = now.lock();
                if n.as_deref() == Some(id.as_str()) {
                    *n = None;
                    let _ = wake.unbounded_send(());
                }
            }
        }
    }
}
