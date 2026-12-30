// SPDX-License-Identifier: MIT OR Apache-2.0
use std::path::Path;
use std::sync::OnceLock;

/// Frontend services required by Flash Lite FSCommand2 implementations.
pub trait DeviceInfo {
    /// Battery charge in percent (0..=100), if a battery is present.
    fn battery_percent(&self) -> Option<u8>;
    /// Signal strength in percent, if known.
    fn signal_percent(&self) -> Option<u8>;
    fn network_name(&self) -> Option<String> {
        None
    }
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

/// The phone's name from the device tree, as movies ask for it: KYF31 or KYF39.
pub fn model() -> &'static str {
    static MODEL: OnceLock<String> = OnceLock::new();
    MODEL.get_or_init(|| {
        model_from(&std::fs::read("/proc/device-tree/compatible").unwrap_or_default())
    })
}

/// KYF31 where the device tree names no Kyocera phone (a PC).
fn model_from(compatible: &[u8]) -> String {
    compatible
        .split(|&b| b == 0)
        .filter_map(|s| std::str::from_utf8(s).ok()?.strip_prefix("kyocera,"))
        .find(|s| !s.is_empty())
        .map_or_else(|| "KYF31".into(), str::to_ascii_uppercase)
}

#[derive(Default)]
pub struct Kyf31Device {
    vibrator: Option<Vibrator>,
    signal: Option<SignalMonitor>,
}

impl Kyf31Device {
    pub fn new() -> Self {
        Self {
            vibrator: Vibrator::start(),
            signal: SignalMonitor::start(),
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
        self.signal.as_ref()?.percent()
    }
    fn network_name(&self) -> Option<String> {
        self.signal.as_ref()?.operator.lock().ok()?.clone()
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
        model()
    }
    fn device(&self) -> &str {
        model()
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

/// One SIM slot as wroomd publishes it (de.abscue.obp.Wroomd.Slot).
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct SlotState {
    pub card_present: bool,
    pub priority: u32,
    pub registered: bool,
    pub signal: u32,
}

/// The shell's rule (homescreen.c sync_cellular): the first slot with a card and a
/// priority decides; not registered (圏外) is 0 bars, not "unknown".
pub fn signal_from_slots(slots: &[SlotState]) -> Option<u8> {
    let slot = slots.iter().find(|s| s.card_present && s.priority > 0)?;
    Some(if slot.registered {
        slot.signal.min(100) as u8
    } else {
        0
    })
}

/// Unknown (no modem service or SIM) is stored as -1.
#[cfg(feature = "dbus")]
const SIGNAL_UNKNOWN: i32 = -1;

/// Polls the modem on a worker thread; fscommand2 only reads the last
/// value, so a slow or missing system bus never stalls an ActionScript frame.
pub struct SignalMonitor {
    value: std::sync::Arc<std::sync::atomic::AtomicI32>,
    operator: std::sync::Arc<std::sync::Mutex<Option<String>>>,
}

impl SignalMonitor {
    #[cfg(feature = "dbus")]
    pub fn start() -> Option<Self> {
        use std::sync::atomic::Ordering;
        let value = std::sync::Arc::new(std::sync::atomic::AtomicI32::new(SIGNAL_UNKNOWN));
        let shared = value.clone();
        let operator = std::sync::Arc::new(std::sync::Mutex::new(None));
        let shared_operator = operator.clone();
        let mm = std::env::var("BANANUI_MODEM_BACKEND").as_deref() == Ok("mm");
        std::thread::Builder::new()
            .name("signal".into())
            .spawn(move || {
                let Ok(conn) = futures::executor::block_on(zbus::Connection::system()) else {
                    return;
                };
                loop {
                    let signal = if mm {
                        let snapshot = futures::executor::block_on(read_mm(&conn));
                        let (signal, operator) = snapshot.unwrap_or_default();
                        *shared_operator.lock().unwrap() = operator;
                        signal
                    } else {
                        let slots = futures::executor::block_on(read_slots(&conn));
                        signal_from_slots(&slots)
                    };
                    let v = signal.map_or(SIGNAL_UNKNOWN, i32::from);
                    shared.store(v, Ordering::Relaxed);
                    std::thread::sleep(std::time::Duration::from_secs(15));
                }
            })
            .ok()?;
        Some(Self { value, operator })
    }

    #[cfg(not(feature = "dbus"))]
    pub fn start() -> Option<Self> {
        None
    }

    fn percent(&self) -> Option<u8> {
        let v = self.value.load(std::sync::atomic::Ordering::Relaxed);
        (v >= 0).then_some(v as u8)
    }
}

#[cfg(feature = "dbus")]
async fn read_slots(conn: &zbus::Connection) -> Vec<SlotState> {
    let mut slots = Vec::new();
    // KYF31 has one modem (qrtr node 0); wroomd numbers further modems upwards.
    for n in 0..2 {
        let path = format!("/de/abscue/obp/Wroomd/qrtr/{n}");
        let Ok(proxy) = zbus::proxy::Builder::<zbus::Proxy>::new(conn)
            .destination("de.abscue.obp.Wroomd")
            .path(path.as_str())
            .interface("de.abscue.obp.Wroomd.Slot")
            .cache_properties(zbus::proxy::CacheProperties::No)
            .build()
            .await
        else {
            continue;
        };
        let (Ok(card_present), Ok(priority), Ok(state), Ok(signal)) = (
            proxy.get_property::<bool>("CardPresent").await,
            proxy.get_property::<u32>("Priority").await,
            proxy.get_property::<String>("NetworkState").await,
            proxy.get_property::<u32>("Signal").await,
        ) else {
            continue;
        };
        slots.push(SlotState {
            card_present,
            priority,
            registered: state == "registered",
            signal,
        });
    }
    slots
}

#[cfg(feature = "dbus")]
fn mm_registered(state: u32) -> bool {
    // Home and roaming, including their SMS-only and CSFB variants.
    matches!(state, 1 | 5..=7 | 9 | 10)
}

#[cfg(feature = "dbus")]
async fn read_mm(conn: &zbus::Connection) -> Option<(Option<u8>, Option<String>)> {
    let proxy = zbus::fdo::ObjectManagerProxy::builder(conn)
        .destination("org.freedesktop.ModemManager1")
        .path("/org/freedesktop/ModemManager1")
        .build()
        .await
        .ok()?;
    let objects = proxy.get_managed_objects().await.ok()?;
    // The selected modem can be recreated with a different path between polls.
    let mut objects: Vec<_> = objects.iter().collect();
    objects.sort_unstable_by_key(|(path, _)| path.as_str());
    for (_, interfaces) in objects {
        let props = |interface| {
            interfaces
                .iter()
                .find_map(|(name, props)| (name.as_str() == interface).then_some(props))
        };
        let Some(modem) = props("org.freedesktop.ModemManager1.Modem") else {
            continue;
        };
        let Some(sim) = modem.get("Sim").and_then(|v| <&zbus::ObjectPath>::try_from(v).ok()) else {
            continue;
        };
        if sim.as_str() == "/" {
            continue;
        }
        let network = props("org.freedesktop.ModemManager1.Modem.Modem3gpp");
        let state = network
            .and_then(|p| p.get("RegistrationState"))
            .and_then(|v| u32::try_from(v).ok());
        let quality = modem
            .get("SignalQuality")
            .and_then(|v| <&zbus::Structure>::try_from(v).ok())
            .and_then(|v| match v.fields() {
                [zbus::Variant::U32(value), zbus::Variant::Bool(_)] => Some((*value).min(100) as u8),
                _ => None,
            });
        let signal = match state {
            Some(state) if mm_registered(state) => quality,
            Some(_) => Some(0),
            None => None,
        };
        let operator = network
            .and_then(|p| p.get("OperatorName"))
            .and_then(|v| <&str>::try_from(v).ok())
            .filter(|name| !name.is_empty())
            .map(str::to_owned);
        return Some((signal, operator));
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn model_comes_from_the_device_tree() {
        assert_eq!(model_from(b"kyocera,kyf39\0qcom,msm8909\0"), "KYF39");
        assert_eq!(model_from(b"kyocera,kyf31\0qcom,msm8909\0"), "KYF31");
        assert_eq!(model_from(b""), "KYF31");
        assert_eq!(model_from(b"raspberrypi,4\0\xff\0"), "KYF31");
    }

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
    fn signal_follows_the_shell_slot_rule() {
        let slot = |card_present, priority, registered, signal| SlotState {
            card_present,
            priority,
            registered,
            signal,
        };
        assert_eq!(signal_from_slots(&[]), None);
        assert_eq!(signal_from_slots(&[slot(false, 1, true, 80)]), None);
        assert_eq!(
            signal_from_slots(&[slot(true, 0, true, 80), slot(true, 1, true, 44)]),
            Some(44)
        );
        assert_eq!(signal_from_slots(&[slot(true, 1, false, 44)]), Some(0));
        assert_eq!(signal_from_slots(&[slot(true, 1, true, 250)]), Some(100));
    }

    #[cfg(feature = "dbus")]
    #[test]
    fn mm_registration_distinguishes_service_from_search_and_emergency() {
        for state in 0..=11 {
            assert_eq!(mm_registered(state), [1, 5, 6, 7, 9, 10].contains(&state));
        }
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
