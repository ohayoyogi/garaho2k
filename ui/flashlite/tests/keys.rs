// SPDX-License-Identifier: MIT OR Apache-2.0
// Exercise the real AVM1 focus and selection state in both player profiles.
use flashlite_player::{device, flashlite, input};
use ruffle_core::{
    FloatDuration, Player, PlayerBuilder,
    events::{KeyCode, PlayerEvent, TextControlCode},
    limits::ExecutionLimit,
    tag_utils::movie_from_path,
};
use std::{fs, path::PathBuf, process::Command};

struct Fixtures(PathBuf);

impl Fixtures {
    fn new() -> Self {
        let dir = std::env::temp_dir().join(format!(
            "flashlite-keys-{}-{}",
            std::process::id(),
            std::thread::current().name().unwrap()
        ));
        fs::create_dir(&dir).unwrap();
        let fixtures = Self(dir);
        let status = Command::new("python3")
            .args(["-B", "../flashlite-standby/make_key_tests.py"])
            .arg(&fixtures.0)
            .status()
            .unwrap();
        assert!(status.success());
        fixtures
    }

    fn headless(&self, name: &str, keys: &str, frames: usize) -> String {
        let dump = self.0.join(format!("{name}.frames"));
        let output = Command::new(env!("CARGO_BIN_EXE_flashlite-player"))
            .args(["--display", "none", "--audio", "none", "--renderer", "cpu"])
            .args(["--frames", "30", "--dump"])
            .arg(&dump)
            .arg(self.0.join(name))
            .env(
                "ALSA_CONFIG_PATH",
                concat!(env!("CARGO_MANIFEST_DIR"), "/tests/asound-file.conf"),
            )
            .env_remove("DBUS_SESSION_BUS_ADDRESS")
            .env("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/dev/null")
            .env("FLASHLITE_KEYS", keys)
            .env("FLASHLITE_TRACE", "1")
            .output()
            .unwrap();
        let log = String::from_utf8_lossy(&output.stderr);
        assert!(output.status.success(), "{log}");
        assert_eq!(fs::read_dir(&dump).unwrap().count(), frames, "{log}");
        log.into_owned()
    }
}

impl Drop for Fixtures {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn with_movie(name: &str, lite: bool, test: impl FnOnce(&mut Player)) {
    let fixtures = Fixtures::new();
    let movie = movie_from_path(fixtures.0.join(name), None).unwrap();
    let mut builder = PlayerBuilder::new().with_movie(movie).with_autoplay(true);
    if lite {
        builder = builder
            .with_flash_lite(flashlite::profile(flashlite::ProfileChoice::Fl21, false).unwrap())
            .with_fs_command2_provider(Box::new(flashlite::Provider::new(
                device::Kyf31Device::default(),
                Default::default(),
            )));
    }
    let player = builder.build();
    let mut p = player.lock().unwrap();
    p.preload(&mut ExecutionLimit::none());
    p.tick(FloatDuration::from_secs(1.0 / 15.0));
    test(&mut p);
}

fn digits(p: &mut Player) -> String {
    p.mutate_with_update_context(|c| {
        c.focus_tracker
            .get_as_edit_text()
            .unwrap()
            .text()
            .to_utf8_lossy()
            .into_owned()
    })
}

fn tap(p: &mut Player, lite: bool, sym: u32) {
    for down in [true, false] {
        assert!(input::handle_key(p, lite, sym, down).is_continue());
    }
}

const CLEAR: u32 = 0xff08;

#[test]
fn clear_edits_once_and_never_exits_an_empty_field() {
    for lite in [true, false] {
        with_movie("fl_edit.swf", lite, |p| {
            assert!(input::handle_key(p, lite, CLEAR, true).is_break());
            assert!(input::handle_key(p, lite, CLEAR, false).is_continue());
            p.mutate_with_update_context(|c| {
                let tracker = c.focus_tracker;
                tracker.cycle(c, false);
            });
            tap(p, lite, CLEAR);
            assert_eq!(digits(p), "");
            for sym in b"123" {
                tap(p, lite, u32::from(*sym));
            }
            assert_eq!(digits(p), "123");
            tap(p, lite, CLEAR);
            assert_eq!(digits(p), "12");
            p.handle_event(PlayerEvent::TextControl {
                code: TextControlCode::MoveLeftDocument,
            });
            tap(p, lite, CLEAR);
            assert_eq!(digits(p), "12");
            p.handle_event(PlayerEvent::TextControl {
                code: TextControlCode::SelectAll,
            });
            tap(p, lite, CLEAR);
            assert_eq!(digits(p), "1");
            p.mutate_with_update_context(|c| {
                c.focus_tracker.get_as_edit_text().unwrap().set_editable(false);
            });
            assert!(input::handle_key(p, lite, CLEAR, true).is_break());
        });
    }
}

#[test]
fn clear_on_button_exits() {
    with_movie("fl_edit.swf", true, |p| {
        tap(p, true, 0xff54);
        assert_eq!(digits(p), "");
        tap(p, true, 0xff54);
        p.mutate_with_update_context(|c| {
            assert!(c.focus_tracker.get().is_some());
            assert!(c.focus_tracker.get_as_edit_text().is_none());
        });
        assert!(input::handle_key(p, true, CLEAR, true).is_break());
    });
}

#[test]
fn soft_key_down_and_up() {
    for lite in [true, false] {
        with_movie("fl_soft.swf", lite, |p| {
            for sym in [0xffbf, 0x100812b9] {
                for down in [true, false] {
                    assert!(input::handle_key(p, lite, sym, down).is_continue());
                    let pressed = p.mutate_with_update_context(|c| {
                        c.input.is_key_down(KeyCode::PAGE_DOWN)
                    });
                    assert_eq!(pressed, down);
                }
            }
        });
    }
}

#[test]
fn scripted_clear_returns_from_the_button() {
    // Select asks the button to report the bound text. The second Clear
    // exits successfully before frame 16, instead of rendering all 30.
    let log = Fixtures::new().headless("fl_edit.swf", "2:D,4:1,6:2,8:3,10:C,12:D,14:S,16:C", 16);
    assert!(log.contains(r#"fscommand2 TestDigits [String("12")]"#), "{log}");
}

#[test]
fn scripted_right_soft_key_hold_reaches_the_movie() {
    // 24 frames at 15 fps. Check the SWF's Key listener, not the host key log.
    let log = Fixtures::new().headless("fl_soft.swf", "2:]:24", 30);
    let (_, after_down) = log.split_once(r#"fscommand2 TestKey [String("Down: soft2")]"#).unwrap();
    assert!(after_down.contains(r#"fscommand2 TestKey [String("Up: soft2")]"#), "{log}");
}
