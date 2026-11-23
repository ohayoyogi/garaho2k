use std::path::Path;

/// Frontend services required by Flash Lite FSCommand2 implementations.
pub trait DeviceInfo {
    /// Battery charge in percent (0..=100), if a battery is present.
    fn battery_percent(&self) -> Option<u8>;
    /// Signal strength in percent, if known.
    fn signal_percent(&self) -> Option<u8>;
    /// Vibrate `repeat` times: on for `on_ms`, then off for `off_ms`.
    fn vibrate(&mut self, on_ms: u32, off_ms: u32, repeat: u32) -> bool;
    fn stop_vibrate(&mut self);
    fn platform(&self) -> &str;
    fn device(&self) -> &str;
    fn language(&self) -> &str;
}

/// One vibration pattern step for feedbackd: (amplitude 0..1, duration ms).
pub type Pattern = Vec<(f64, u32)>;

/// Flash Lite StartVibrate(on, off, repeat) as a feedbackd Haptic pattern.
/// Durations are clamped to 5 s per step and the repeat count to 3, which is what
/// Flash Lite 1.1 documents as the handset maximum; the whole pattern stays short.
pub fn vibrate_pattern(on_ms: u32, off_ms: u32, repeat: u32) -> Pattern {
    let (on, off, repeat) = (on_ms.min(5000), off_ms.min(5000), repeat.clamp(1, 3));
    let mut p = Vec::new();
    for i in 0..repeat {
        if on > 0 {
            p.push((1.0, on));
        }
        if off > 0 && i + 1 < repeat {
            p.push((0.0, off));
        }
    }
    p
}

#[derive(Default)]
pub struct Kyf31Device {
    vibrator: Option<Vibrator>,
}

impl Kyf31Device {
    pub fn new() -> Self {
        Self {
            vibrator: Vibrator::start(),
        }
    }

    pub fn battery_at(root: &Path) -> Option<u8> {
        std::fs::read_dir(root).ok()?.flatten().find_map(|entry| {
            let path = entry.path();
            if std::fs::read_to_string(path.join("type")).ok()?.trim() != "Battery" {
                return None;
            }
            let capacity = std::fs::read_to_string(path.join("capacity"))
                .ok()?
                .trim()
                .parse::<u8>()
                .ok()?;
            (capacity <= 100).then_some(capacity)
        })
    }
}

impl DeviceInfo for Kyf31Device {
    fn battery_percent(&self) -> Option<u8> {
        Self::battery_at(Path::new("/sys/class/power_supply"))
    }
    fn signal_percent(&self) -> Option<u8> {
        None
    }
    fn vibrate(&mut self, on_ms: u32, off_ms: u32, repeat: u32) -> bool {
        match &self.vibrator {
            Some(v) => v.send(vibrate_pattern(on_ms, off_ms, repeat)),
            None => {
                eprintln!("振動: feedbackd が使えません（{on_ms}/{off_ms} ms x{repeat}）");
                false
            }
        }
    }
    fn stop_vibrate(&mut self) {
        if let Some(v) = &self.vibrator {
            v.send(Vec::new());
        }
    }
    fn platform(&self) -> &str {
        "KYF31"
    }
    fn device(&self) -> &str {
        "KYF31"
    }
    fn language(&self) -> &str {
        "ja"
    }
}

impl Drop for Kyf31Device {
    fn drop(&mut self) {
        self.stop_vibrate();
    }
}

/// feedbackd's org.sigxcpu.Feedback.Haptic.Vibrate(s app_id, a(du) pattern) on the session bus,
/// called from a worker thread so a slow bus never stalls rendering. An empty pattern stops.
pub struct Vibrator {
    tx: std::sync::mpsc::Sender<Pattern>,
}

impl Vibrator {
    #[cfg(feature = "dbus")]
    pub fn start() -> Option<Self> {
        std::env::var_os("DBUS_SESSION_BUS_ADDRESS")?;
        let (tx, rx) = std::sync::mpsc::channel::<Pattern>();
        std::thread::Builder::new()
            .name("feedback".into())
            .spawn(move || {
                let conn = match futures::executor::block_on(zbus::Connection::session()) {
                    Ok(c) => c,
                    Err(e) => {
                        eprintln!("振動: セッションバスに接続できません: {e}");
                        return;
                    }
                };
                while let Ok(pattern) = rx.recv() {
                    let r = futures::executor::block_on(conn.call_method(
                        Some("org.sigxcpu.Feedback"),
                        "/org/sigxcpu/Feedback",
                        Some("org.sigxcpu.Feedback.Haptic"),
                        "Vibrate",
                        &("org.bananui.FlashLitePlayer", pattern),
                    ));
                    if let Err(e) = r {
                        eprintln!("振動: feedbackd の呼び出しに失敗: {e}");
                    }
                }
            })
            .ok()?;
        Some(Self { tx })
    }

    #[cfg(not(feature = "dbus"))]
    pub fn start() -> Option<Self> {
        None
    }

    fn send(&self, pattern: Pattern) -> bool {
        self.tx.send(pattern).is_ok()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn pattern_repeats_without_trailing_pause() {
        assert_eq!(
            vibrate_pattern(300, 200, 2),
            vec![(1.0, 300), (0.0, 200), (1.0, 300)]
        );
        assert_eq!(vibrate_pattern(100, 0, 1), vec![(1.0, 100)]);
    }

    #[test]
    fn pattern_is_clamped() {
        let p = vibrate_pattern(60_000, 60_000, 10);
        assert_eq!(p.len(), 5);
        assert!(p.iter().all(|&(_, ms)| ms <= 5000));
    }

    #[test]
    fn battery_reads_battery_type_only() {
        let dir = std::env::temp_dir().join(format!("flp-bat-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        for (name, ty, cap) in [("usb", "USB", "0"), ("bat", "Battery", "87")] {
            std::fs::create_dir_all(dir.join(name)).unwrap();
            std::fs::write(dir.join(name).join("type"), ty).unwrap();
            std::fs::write(dir.join(name).join("capacity"), cap).unwrap();
        }
        assert_eq!(Kyf31Device::battery_at(&dir), Some(87));
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
