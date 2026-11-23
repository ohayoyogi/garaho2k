use std::path::Path;

/// Frontend services required by Flash Lite FSCommand2 implementations.
pub trait DeviceInfo {
    fn battery_level(&self) -> Option<u8>;
    fn battery_max(&self) -> u8 {
        100
    }
    fn signal_level(&self) -> Option<u8>;
    fn vibrate(&mut self, milliseconds: u32) -> bool;
    fn set_soft_keys(&mut self, left: &str, right: &str);
    fn fullscreen(&mut self, enabled: bool);
    fn quality(&mut self, quality: &str);
    fn platform(&self) -> &str;
    fn device(&self) -> &str;
    fn language(&self) -> &str;
}

#[derive(Default)]
pub struct Kyf31Device {
    pub soft_keys: Option<(String, String)>,
}

impl Kyf31Device {
    fn battery_at(root: &Path) -> Option<u8> {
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
    fn battery_level(&self) -> Option<u8> {
        Self::battery_at(Path::new("/sys/class/power_supply"))
    }
    fn signal_level(&self) -> Option<u8> {
        None
    }
    fn vibrate(&mut self, _milliseconds: u32) -> bool {
        false
    }
    fn set_soft_keys(&mut self, left: &str, right: &str) {
        self.soft_keys = Some((left.into(), right.into()));
    }
    fn fullscreen(&mut self, _enabled: bool) {}
    fn quality(&mut self, _quality: &str) {}
    fn platform(&self) -> &str {
        "Linux"
    }
    fn device(&self) -> &str {
        "KYF31"
    }
    fn language(&self) -> &str {
        "ja"
    }
}

// TODO: Adapt DeviceInfo to the FSCommand2 provider API on Ruffle's flashlite
// branch once that API lands. The core currently has no caller for this seam.
pub struct FsCommand2Adapter<D: DeviceInfo>(pub D);
