// SPDX-License-Identifier: MIT OR Apache-2.0
//! Flash Lite identity and FSCommand2 for the KYF31.
use crate::device::DeviceInfo;
use ruffle_core::FlashLiteProfile;
use ruffle_core::external::{
    DeviceSoundFormat, FsCommand2Provider, FsCommand2Result, Value, fs_command2_local_time,
};
use ruffle_render::quality::StageQuality;
use std::{
    path::PathBuf,
    sync::{Arc, Mutex},
};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ProfileChoice {
    Auto,
    Fl11,
    Fl21,
    Fl30,
    None,
}

impl std::str::FromStr for ProfileChoice {
    type Err = String;
    fn from_str(s: &str) -> Result<Self, String> {
        Ok(match s {
            "auto" => Self::Auto,
            "fl11" => Self::Fl11,
            "fl21" => Self::Fl21,
            "fl30" => Self::Fl30,
            "none" => Self::None,
            _ => return Err(format!("不明なプロファイル: {s}")),
        })
    }
}

/// Picks the Flash Lite generation from the SWF version: SWF 4 and older were authored for
/// Flash Lite 1.x, 5-7 for 2.x (Flash Player 7 based), 8 and newer for 3.x (Flash 8 based).
pub fn resolve(choice: ProfileChoice, swf_version: u8) -> ProfileChoice {
    match choice {
        ProfileChoice::Auto => match swf_version {
            0..=4 => ProfileChoice::Fl11,
            5..=7 => ProfileChoice::Fl21,
            _ => ProfileChoice::Fl30,
        },
        c => c,
    }
}

/// The identity strings. The 1.1 `$version` follows the example in Adobe's Flash Lite 1.x
/// ActionScript reference ("5, 2, 12, 0"); the 2.x/3.x `System.capabilities.version` strings
/// ("FL 7,..." / "FL 8,...") follow the player generation and are not taken from a real handset.
pub fn profile(choice: ProfileChoice, audio: bool) -> Option<FlashLiteProfile> {
    let (version, caps_version) = match choice {
        ProfileChoice::Fl11 => ("5, 2, 12, 0", "FL 5,2,12,0"),
        ProfileChoice::Fl21 => ("FL 7,1,0,0", "FL 7,1,0,0"),
        ProfileChoice::Fl30 => ("FL 8,0,0,0", "FL 8,0,0,0"),
        ProfileChoice::Auto | ProfileChoice::None => return None,
    };
    let mut p = FlashLiteProfile {
        version: version.into(),
        capabilities_version: caps_version.into(),
        os: crate::device::model().into(),
        manufacturer: crate::device::model().into(),
        ..Default::default()
    };
    p.capabilities.insert("_capLoadData".into(), 1.0);
    p.capabilities.insert("_cap4WayKeyAS".into(), 1.0);
    if audio {
        p.capabilities.insert("_capStreamSound".into(), 1.0);
        p.capabilities.insert("_capMP3".into(), 1.0);
    }
    // _capMIDI/_capSMAF/_capMFi stay undefined until device sound can actually play.
    Some(p)
}

/// Requests from FSCommand2 that the frontend applies on its own thread.
#[derive(Default, Debug)]
pub struct Requests {
    /// Some(Some(labels)) after SetSoftKeys, Some(None) after ResetSoftKeys.
    pub soft_keys: Option<Option<(String, String)>>,
    pub quality: Option<StageQuality>,
    pub fullscreen: Option<bool>,
    pub quit: bool,
}

pub type SharedRequests = Arc<Mutex<Requests>>;

/// Battery level steps reported to content. Handsets reported a small range (bars), not
/// percent; content usually draws `level / max` or one icon per step.
pub const BATTERY_STEPS: u8 = 5;
const MAX_VOLUME_LEVEL: u8 = 10;

pub struct Provider<D> {
    device: Mutex<D>,
    requests: SharedRequests,
    external_power: Box<dyn Fn() -> bool + Send>,
    volume_config: PathBuf,
}

impl<D: DeviceInfo> Provider<D> {
    pub fn new(device: D, requests: SharedRequests) -> Self {
        Self {
            device: Mutex::new(device),
            requests,
            external_power: Box::new(external_power_online),
            volume_config: std::env::var_os("BANANUI_AUDIO_CONFIG")
                .filter(|path| !path.is_empty())
                .map_or_else(|| PathBuf::from("/etc/bananui/audio.ini"), PathBuf::from),
        }
    }

    #[cfg(test)]
    fn with_power(mut self, f: impl Fn() -> bool + Send + 'static) -> Self {
        self.external_power = Box::new(f);
        self
    }

    fn handle(&self, command: &str, args: &[Value]) -> FsCommand2Result {
        let ok = num(0.0);
        let unsupported = num(-1.0);
        let mut dev = self.device.lock().unwrap();
        match command {
            "GetBatteryLevel" => dev
                .battery_percent()
                .map(|p| num(((u32::from(p) * u32::from(BATTERY_STEPS) + 50) / 100) as f64))
                .unwrap_or(unsupported),
            "GetMaxBatteryLevel" => match dev.battery_percent() {
                Some(_) => num(f64::from(BATTERY_STEPS)),
                None => unsupported,
            },
            // 0: battery, 1: external power (Flash Lite 1.1 reference).
            "GetPowerSource" => num(if (self.external_power)() { 1.0 } else { 0.0 }),
            "GetSignalLevel" | "GetMaxSignalLevel" => match dev.signal_percent() {
                Some(p) if command == "GetSignalLevel" => {
                    num(((u32::from(p) * 4 + 50) / 100) as f64)
                }
                Some(_) => num(4.0),
                None => unsupported,
            },
            "GetNetworkName" => dev
                .network_name()
                .as_deref()
                .map(out)
                .unwrap_or(unsupported),
            "GetDevice" => out(dev.device()),
            "GetPlatform" => out(dev.platform()),
            "GetLanguage" => out(dev.language()),
            // Never expose IMEI/serials to content.
            "GetDeviceID" => unsupported,
            "GetMaxVolumeLevel" => num(f64::from(MAX_VOLUME_LEVEL)),
            "GetVolumeLevel" => std::fs::read_to_string(&self.volume_config)
                .ok()
                .as_deref()
                .and_then(parse_media_volume)
                .map(|v| num(f64::from(v)))
                .unwrap_or(unsupported),
            "StartVibrate" => {
                let on = arg_num(args, 0).unwrap_or(0.0).max(0.0) as u32;
                let off = arg_num(args, 1).unwrap_or(0.0).max(0.0) as u32;
                let repeat = arg_num(args, 2).unwrap_or(1.0).max(1.0) as u32;
                if on == 0 {
                    num(1.0)
                } else if dev.vibrate(on, off, repeat) {
                    ok
                } else {
                    unsupported
                }
            }
            "StopVibrate" => {
                dev.stop_vibrate();
                ok
            }
            "SetSoftKeys" => {
                let left = arg_str(args, 0).unwrap_or_default();
                let right = arg_str(args, 1).unwrap_or_default();
                self.requests.lock().unwrap().soft_keys = Some(Some((left, right)));
                ok
            }
            "ResetSoftKeys" => {
                self.requests.lock().unwrap().soft_keys = Some(None);
                ok
            }
            "FullScreen" => {
                let on = arg_bool(args, 0).unwrap_or(true);
                self.requests.lock().unwrap().fullscreen = Some(on);
                ok
            }
            "SetQuality" => {
                let q = match arg_str(args, 0).as_deref() {
                    Some("high") => StageQuality::High,
                    Some("medium") => StageQuality::Medium,
                    Some("low") => StageQuality::Low,
                    _ => return unsupported,
                };
                self.requests.lock().unwrap().quality = Some(q);
                ok
            }
            "Quit" => {
                self.requests.lock().unwrap().quit = true;
                ok
            }
            _ => fs_command2_local_time(command).unwrap_or(unsupported),
        }
    }
}

fn parse_media_volume(config: &str) -> Option<u8> {
    let mut in_volume = false;
    let mut master = None;
    let mut media = None;
    let mut muted = false;
    for line in config.trim_start_matches('\u{feff}').lines().map(str::trim) {
        if let Some(group) = line.strip_prefix('[').and_then(|s| s.strip_suffix(']')) {
            in_volume = group == "volume";
        } else if in_volume
            && !line.starts_with('#')
            && let Some((key, value)) = line.split_once('=')
        {
            let value = value.trim();
            match key.trim() {
                "master" => master = value.parse::<i32>().ok(),
                "media" => media = value.parse::<i32>().ok(),
                "muted" => muted = value == "true",
                _ => {}
            }
        }
    }
    if muted || master.is_some_and(|v| v <= 0) {
        Some(0)
    } else {
        media.map(|v| v.clamp(0, i32::from(MAX_VOLUME_LEVEL)) as u8)
    }
}

impl<D: DeviceInfo> FsCommand2Provider for Provider<D> {
    fn on_fs_command2(&self, command: &str, args: &[Value]) -> FsCommand2Result {
        let r = self.handle(command, args);
        if std::env::var_os("FLASHLITE_TRACE").is_some() {
            eprintln!("fscommand2 {command} {args:?} -> {:?}", r.value);
        }
        r
    }

    fn play_device_sound(&self, id: u32, format: DeviceSoundFormat, data: &[u8], loops: u16) {
        // No synth yet: record what the content asked for.
        eprintln!(
            "デバイスサウンド {id}: {format:?} {} バイト、ループ {loops}（未対応のため無音）",
            data.len()
        );
        if let Some(dir) = std::env::var_os("FLASHLITE_DEVICE_SOUND_DUMP").filter(|s| !s.is_empty()) {
            let dir = PathBuf::from(dir);
            let ext = device_sound_extension(data);
            let path = dir.join(format!("{id}.{ext}"));
            if let Err(e) = std::fs::create_dir_all(&dir).and_then(|()| std::fs::write(&path, data)) {
                eprintln!("デバイスサウンドの保存に失敗: {}: {e}", path.display());
            }
        }
    }

    fn stop_device_sound(&self, _id: u32) {}

    fn stop_all_device_sounds(&self) {}
}

fn device_sound_extension(data: &[u8]) -> &'static str {
    match DeviceSoundFormat::sniff(data, 15) {
        DeviceSoundFormat::Midi => "mid",
        DeviceSoundFormat::Smaf => "mmf",
        DeviceSoundFormat::Mld | DeviceSoundFormat::Mfi => "mld",
        DeviceSoundFormat::Unknown(_) => "bin",
    }
}

fn num(v: f64) -> FsCommand2Result {
    FsCommand2Result {
        value: Value::Number(v),
        variable_value: None,
    }
}

/// Commands that write their answer into the variable named by the first argument.
fn out(s: &str) -> FsCommand2Result {
    FsCommand2Result {
        value: Value::Number(0.0),
        variable_value: Some(Value::String(s.into())),
    }
}

fn arg_num(args: &[Value], i: usize) -> Option<f64> {
    match args.get(i)? {
        Value::Number(n) => Some(*n),
        Value::Bool(b) => Some(f64::from(u8::from(*b))),
        Value::String(s) => s.trim().parse().ok(),
        _ => None,
    }
}

fn arg_str(args: &[Value], i: usize) -> Option<String> {
    match args.get(i)? {
        Value::String(s) => Some(s.clone()),
        Value::Number(n) => Some(n.to_string()),
        Value::Bool(b) => Some(b.to_string()),
        _ => None,
    }
}

fn arg_bool(args: &[Value], i: usize) -> Option<bool> {
    match args.get(i)? {
        Value::Bool(b) => Some(*b),
        Value::Number(n) => Some(*n != 0.0),
        Value::String(s) => Some(s.eq_ignore_ascii_case("true") || s == "1"),
        _ => None,
    }
}

/// Any non-battery power supply (USB, Mains) online.
fn external_power_online() -> bool {
    let Ok(dir) = std::fs::read_dir(crate::device::power_supply_dir()) else {
        return false;
    };
    dir.flatten().any(|e| {
        let p = e.path();
        let ty = std::fs::read_to_string(p.join("type")).unwrap_or_default();
        ty.trim() != "Battery"
            && std::fs::read_to_string(p.join("online")).is_ok_and(|s| s.trim() == "1")
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn device_sound_dump_uses_payload_signature() {
        for (data, ext) in [
            (b"MThd\0".as_slice(), "mid"),
            (b"MMMD\0".as_slice(), "mmf"),
            (b"melo\0".as_slice(), "mld"),
            (b"MTh".as_slice(), "bin"),
            (b"RIFF".as_slice(), "bin"),
            (b"".as_slice(), "bin"),
        ] {
            assert_eq!(device_sound_extension(data), ext);
        }
    }

    #[derive(Default)]
    struct Fake {
        battery: Option<u8>,
        operator: Option<String>,
        vibrations: Vec<(u32, u32, u32)>,
        stopped: u32,
    }
    impl DeviceInfo for Fake {
        fn battery_percent(&self) -> Option<u8> {
            self.battery
        }
        fn signal_percent(&self) -> Option<u8> {
            None
        }
        fn network_name(&self) -> Option<String> {
            self.operator.clone()
        }
        fn vibrate(&mut self, on: u32, off: u32, repeat: u32) -> bool {
            self.vibrations.push((on, off, repeat));
            true
        }
        fn stop_vibrate(&mut self) {
            self.stopped += 1;
        }
        fn platform(&self) -> &str {
            "P"
        }
        fn device(&self) -> &str {
            "D"
        }
        fn language(&self) -> &str {
            "ja"
        }
    }

    fn provider(fake: Fake) -> (Provider<Fake>, SharedRequests) {
        let r = SharedRequests::default();
        (Provider::new(fake, r.clone()).with_power(|| true), r)
    }

    fn value(p: &Provider<Fake>, cmd: &str, args: &[Value]) -> Value {
        p.on_fs_command2(cmd, args).value
    }

    #[test]
    fn media_volume_uses_the_volume_group_and_master_mute() {
        for (ini, expected) in [
            ("[other]\nmedia=8\n", None),
            ("[volume]\nmedia=oops\n", None),
            ("[volume]\nmedia=8\n[other]\nmedia=3\n", Some(8)),
            ("[volume]\nmaster=0\nmedia=8\nmuted=false\n", Some(0)),
            ("[volume]\nmaster=4\nmedia=8\nmuted=true\n", Some(0)),
            ("[volume]\nmaster=4\nmedia=8\nmuted=false\n", Some(8)),
            ("[volume]\n# media=0\n media = 99\n", Some(10)),
            ("[volume]\nmedia=8\nmedia=-1\n", Some(0)),
        ] {
            assert_eq!(parse_media_volume(ini), expected, "{ini}");
        }
    }

    #[test]
    fn fscommand2_reads_current_media_volume() {
        let (mut p, _) = provider(Fake::default());
        let dir = std::env::temp_dir().join(format!("flp-volume-{}", std::process::id()));
        std::fs::create_dir(&dir).unwrap();
        p.volume_config = dir.join("audio.ini");
        assert_eq!(value(&p, "GetMaxVolumeLevel", &[]), Value::Number(10.0));
        assert_eq!(value(&p, "GetVolumeLevel", &[]), Value::Number(-1.0));
        for (ini, level) in [("media=6\n", 6.0), ("media=3\nmuted=true\n", 0.0)] {
            std::fs::write(&p.volume_config, format!("[volume]\n{ini}")).unwrap();
            assert_eq!(value(&p, "GetVolumeLevel", &[]), Value::Number(level));
        }
        assert_eq!(value(&p, "SetVolumeLevel", &[Value::Number(2.0)]), Value::Number(-1.0));
        std::fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn auto_profile_follows_swf_version() {
        assert_eq!(resolve(ProfileChoice::Auto, 4), ProfileChoice::Fl11);
        assert_eq!(resolve(ProfileChoice::Auto, 7), ProfileChoice::Fl21);
        assert_eq!(resolve(ProfileChoice::Auto, 8), ProfileChoice::Fl30);
        assert_eq!(resolve(ProfileChoice::None, 4), ProfileChoice::None);
        assert!(profile(ProfileChoice::None, true).is_none());
        let p = profile(ProfileChoice::Fl11, false).unwrap();
        assert_eq!(p.version, "5, 2, 12, 0");
        assert!(!p.capabilities.contains_key("_capMIDI"));
        assert!(!p.capabilities.contains_key("_capMP3"));
        assert!(
            profile(ProfileChoice::Fl11, true)
                .unwrap()
                .capabilities
                .contains_key("_capMP3")
        );
    }

    #[test]
    fn battery_in_steps() {
        let (p, _) = provider(Fake {
            battery: Some(87),
            ..Default::default()
        });
        assert_eq!(value(&p, "GetBatteryLevel", &[]), Value::Number(4.0));
        assert_eq!(value(&p, "GetMaxBatteryLevel", &[]), Value::Number(5.0));
        assert_eq!(value(&p, "GetPowerSource", &[]), Value::Number(1.0));
        let (p, _) = provider(Fake::default());
        assert_eq!(value(&p, "GetBatteryLevel", &[]), Value::Number(-1.0));
        assert_eq!(value(&p, "GetSignalLevel", &[]), Value::Number(-1.0));
    }

    #[test]
    fn output_variable_commands() {
        let (p, _) = provider(Fake::default());
        let r = p.on_fs_command2("GetLanguage", &[Value::String("lang".into())]);
        assert_eq!(r.value, Value::Number(0.0));
        assert_eq!(r.variable_value, Some(Value::String("ja".into())));
        assert_eq!(value(&p, "GetDeviceID", &[]), Value::Number(-1.0));
    }

    #[test]
    fn requests_reach_the_frontend() {
        let (p, r) = provider(Fake::default());
        let args = [
            Value::String("メニュー".into()),
            Value::String("戻る".into()),
        ];
        assert_eq!(value(&p, "SetSoftKeys", &args), Value::Number(0.0));
        assert_eq!(
            value(&p, "SetQuality", &[Value::String("low".into())]),
            Value::Number(0.0)
        );
        assert_eq!(
            value(&p, "SetQuality", &[Value::String("x".into())]),
            Value::Number(-1.0)
        );
        value(&p, "FullScreen", &[Value::String("true".into())]);
        value(&p, "Quit", &[]);
        let r = r.lock().unwrap();
        assert_eq!(
            r.soft_keys,
            Some(Some(("メニュー".to_string(), "戻る".to_string())))
        );
        assert_eq!(r.quality, Some(StageQuality::Low));
        assert_eq!(r.fullscreen, Some(true));
        assert!(r.quit);
    }

    #[test]
    fn vibrate_commands() {
        let (p, _) = provider(Fake::default());
        let args = [
            Value::Number(300.0),
            Value::Number(200.0),
            Value::Number(2.0),
        ];
        assert_eq!(value(&p, "StartVibrate", &args), Value::Number(0.0));
        assert_eq!(value(&p, "StopVibrate", &[]), Value::Number(0.0));
        let d = p.device.lock().unwrap();
        assert_eq!(d.vibrations, vec![(300, 200, 2)]);
        assert_eq!(d.stopped, 1);
    }

    #[test]
    fn network_name_uses_the_available_operator() {
        let (p, _) = provider(Fake {
            operator: Some("Test network".into()),
            ..Default::default()
        });
        let result = p.on_fs_command2("GetNetworkName", &[Value::String("operator".into())]);
        assert_eq!(result.value, Value::Number(0.0));
        assert_eq!(result.variable_value, Some(Value::String("Test network".into())));
    }

    #[test]
    fn unknown_commands_are_unsupported_and_time_is_local() {
        let (p, _) = provider(Fake::default());
        assert_eq!(value(&p, "GetNetworkName", &[]), Value::Number(-1.0));
        match value(&p, "GetTimeHours", &[]) {
            Value::Number(h) => assert!((0.0..24.0).contains(&h)),
            v => panic!("{v:?}"),
        }
    }
}
