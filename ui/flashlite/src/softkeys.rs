// SPDX-License-Identifier: MIT OR Apache-2.0
//! Client for the bananui soft-key protocol.
use std::{
    io::{Read, Write},
    os::{
        fd::{AsRawFd, FromRawFd, RawFd},
        unix::{ffi::OsStrExt, net::UnixStream},
    },
    path::PathBuf,
    time::{Duration, Instant},
};

fn labels_line(labels: [&str; 4]) -> Option<String> {
    let mut out = String::from("labels ");
    for (i, label) in labels.iter().enumerate() {
        if i != 0 {
            out.push('\t');
        }
        for c in label.chars() {
            match c {
                '\\' => out.push_str("\\\\"),
                '\t' => out.push_str("\\t"),
                '\n' => out.push_str("\\n"),
                '\r' => out.push_str("\\r"),
                c if c.is_ascii_control() => return None,
                c => out.push(c),
            }
            if out.len() > 4096 {
                return None;
            }
        }
    }
    if out.len() > 4096 {
        return None;
    }
    out.push('\n');
    Some(out)
}

fn connect_nonblocking(path: &std::path::Path) -> std::io::Result<UnixStream> {
    let bytes = path.as_os_str().as_bytes();
    let mut addr: libc::sockaddr_un = unsafe { std::mem::zeroed() };
    if bytes.is_empty() || bytes.len() >= addr.sun_path.len() {
        return Err(std::io::Error::new(
            std::io::ErrorKind::InvalidInput,
            "invalid socket path",
        ));
    }
    addr.sun_family = libc::AF_UNIX as libc::sa_family_t;
    for (dst, src) in addr.sun_path.iter_mut().zip(bytes) {
        *dst = *src as libc::c_char;
    }
    let fd = unsafe {
        libc::socket(
            libc::AF_UNIX,
            libc::SOCK_STREAM | libc::SOCK_NONBLOCK | libc::SOCK_CLOEXEC,
            0,
        )
    };
    if fd < 0 {
        return Err(std::io::Error::last_os_error());
    }
    let stream = unsafe { UnixStream::from_raw_fd(fd) };
    let result = unsafe {
        libc::connect(
            fd,
            &addr as *const _ as *const libc::sockaddr,
            (std::mem::offset_of!(libc::sockaddr_un, sun_path) + bytes.len() + 1)
                as libc::socklen_t,
        )
    };
    if result < 0 {
        let error = std::io::Error::last_os_error();
        if error.raw_os_error() != Some(libc::EINPROGRESS) {
            return Err(error);
        }
    }
    Ok(stream)
}

pub struct SoftKeys {
    stream: Option<UnixStream>,
    pending: Vec<u8>,
    written: usize,
    desired: String,
    dirty: bool,
    foreground: bool,
    retry: Instant,
    retry_delay: Duration,
}
impl Default for SoftKeys {
    fn default() -> Self {
        Self {
            stream: None,
            pending: Vec::new(),
            written: 0,
            desired: labels_line(["メニュー", "終了", "", ""]).unwrap(),
            dirty: true,
            foreground: true,
            retry: Instant::now(),
            retry_delay: Duration::from_secs(1),
        }
    }
}
impl SoftKeys {
    pub fn set_labels(&mut self, left: &str, right: &str) {
        self.set_all([left, right, "", ""]);
    }
    /// All four slots: the top soft keys, then mail (bottom-left) and browser (bottom-right).
    pub fn set_all(&mut self, labels: [&str; 4]) {
        let line = labels_line(labels).unwrap_or_else(|| labels_line(["", "", "", ""]).unwrap());
        if self.desired != line {
            self.desired = line;
            self.dirty = true;
        }
    }
    pub fn set_foreground(&mut self, foreground: bool) {
        if self.foreground != foreground {
            self.foreground = foreground;
            self.dirty = true;
        }
    }
    fn disconnect(&mut self, now: Instant) {
        self.stream = None;
        self.pending.clear();
        self.written = 0;
        self.dirty = true;
        self.retry = now + self.retry_delay;
        self.retry_delay = (self.retry_delay * 2).min(Duration::from_secs(30));
    }
    /// Socket readiness and retry deadline for the frontend poll loop.
    pub fn poll_interest(&self) -> Option<(RawFd, bool)> {
        self.stream.as_ref().map(|s| {
            (
                s.as_raw_fd(),
                self.dirty || self.written < self.pending.len(),
            )
        })
    }
    pub fn retry_deadline(&self) -> Option<Instant> {
        if self.stream.is_none() {
            Some(self.retry)
        } else {
            None
        }
    }
    /// Called from the frontend event loop; all I/O after connection is nonblocking.
    pub fn dispatch(&mut self, now: Instant) {
        if self.stream.is_none() && now >= self.retry {
            let path = std::env::var_os("XDG_RUNTIME_DIR")
                .map(|p| PathBuf::from(p).join("bananui-softkeys"));
            match path.and_then(|p| connect_nonblocking(&p).ok()) {
                Some(stream) if stream.set_nonblocking(true).is_ok() => {
                    self.stream = Some(stream);
                    self.pending =
                        format!("hello 1 {}\ntitle flashlite-player\n", crate::APP_ID).into_bytes();
                    self.written = 0;
                }
                _ => {
                    self.disconnect(now);
                    return;
                }
            }
        }
        let Some(stream) = self.stream.as_mut() else {
            return;
        };
        if self.written == self.pending.len() && self.dirty {
            self.pending = if self.foreground {
                self.desired.as_bytes().to_vec()
            } else {
                b"clear\n".to_vec()
            };
            self.written = 0;
            self.dirty = false;
        }
        while self.written < self.pending.len() {
            match stream.write(&self.pending[self.written..]) {
                Ok(0) => {
                    self.disconnect(now);
                    return;
                }
                Ok(n) => {
                    self.written += n;
                    self.retry_delay = Duration::from_secs(1);
                }
                Err(e) if e.kind() == std::io::ErrorKind::WouldBlock => break,
                Err(e) if e.kind() == std::io::ErrorKind::Interrupted => continue,
                Err(_) => {
                    self.disconnect(now);
                    return;
                }
            }
        }
        let mut buf = [0; 128];
        match stream.read(&mut buf) {
            Ok(0) => self.disconnect(now),
            Err(e)
                if e.kind() != std::io::ErrorKind::WouldBlock
                    && e.kind() != std::io::ErrorKind::Interrupted =>
            {
                self.disconnect(now)
            }
            _ => (),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn protocol_escaping_and_limits() {
        assert_eq!(
            labels_line(["左\\", "a\tb\nc\rd", "", ""]).unwrap(),
            "labels 左\\\\\ta\\tb\\nc\\rd\t\t\n"
        );
        assert!(labels_line(["\u{1}", "", "", ""]).is_none());
        assert!(labels_line([&"x".repeat(4096), "", "", ""]).is_none());
    }
}
