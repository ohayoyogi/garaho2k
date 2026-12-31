// SPDX-License-Identifier: MIT OR Apache-2.0
use anyhow::{Context, Result, ensure};
use std::{
    fs::OpenOptions,
    os::fd::AsRawFd,
    path::Path,
    sync::atomic::{AtomicU32, Ordering},
};

/// Native little-endian fields shared with the shell (`BFW2`). The sequence is odd while a
/// frame is being written and even when complete. `base` is the sequence of the frame this
/// one differs from in `damage` only (0: everything may have changed); a reader that holds
/// frame `base` can copy just the damage rectangle.
#[repr(C)]
struct Header {
    magic: [u8; 4],
    width: u32,
    height: u32,
    stride: u32,
    format: u32,
    sequence: AtomicU32,
    base: AtomicU32,
    /// x0, y0, x1, y1 in frame pixels, exclusive ends.
    damage: [AtomicU32; 4],
    reserved: u32,
}
const HEADER_SIZE: usize = 48;
fn begin_write(header: &Header) -> u32 {
    let seq = header.sequence.load(Ordering::Relaxed).wrapping_add(1) | 1;
    header.sequence.store(seq, Ordering::SeqCst);
    std::sync::atomic::fence(Ordering::SeqCst);
    seq
}
fn finish_write(header: &Header, seq: u32) {
    header
        .sequence
        .store(seq.wrapping_add(1), Ordering::Release);
}
pub struct Frame {
    ptr: *mut u8,
    len: usize,
    width: usize,
    height: usize,
    /// Sequence of the last complete frame (0 before the first).
    last: u32,
}
impl Frame {
    pub fn create(path: &Path, width: u32, height: u32) -> Result<Self> {
        ensure!(
            width > 0 && height > 0 && width <= 4096 && height <= 4096,
            "画面サイズが不正です"
        );
        let len = HEADER_SIZE + width as usize * height as usize * 4;
        let file = OpenOptions::new()
            .read(true)
            .write(true)
            .create(true)
            .truncate(true)
            .open(path)
            .context("フレームを作成できません")?;
        file.set_len(len as u64)?;
        let ptr = unsafe {
            libc::mmap(
                std::ptr::null_mut(),
                len,
                libc::PROT_READ | libc::PROT_WRITE,
                libc::MAP_SHARED,
                file.as_raw_fd(),
                0,
            )
        };
        ensure!(ptr != libc::MAP_FAILED, "フレームを共有できません");
        let ptr = ptr.cast::<u8>();
        unsafe {
            ptr.cast::<Header>().write(Header {
                magic: *b"BFW2",
                width,
                height,
                stride: width * 4,
                format: 1,
                sequence: AtomicU32::new(0),
                base: AtomicU32::new(0),
                damage: [0, 0, width, height].map(AtomicU32::new),
                reserved: 0,
            });
        }
        Ok(Self {
            ptr,
            len,
            width: width as usize,
            height: height as usize,
            last: 0,
        })
    }

    /// Writes a frame. `damage` (x0, y0, x1, y1) bounds what changed since the previous
    /// write; only that part is converted. None: the whole frame.
    pub fn write(&mut self, pixels: &[u8], stride: usize, damage: Option<(u32, u32, u32, u32)>) {
        let header = unsafe { &*self.ptr.cast::<Header>() };
        let (w, h) = (self.width as u32, self.height as u32);
        let (rect, base) = match damage {
            Some((x0, y0, x1, y1)) if self.last != 0 => {
                let r = (x0.min(w), y0.min(h), x1.min(w), y1.min(h));
                if r.0 >= r.2 || r.1 >= r.3 {
                    return; // nothing changed: keep the frame and its sequence
                }
                (r, self.last)
            }
            _ => ((0, 0, w, h), 0),
        };
        let seq = begin_write(header);
        header.base.store(base, Ordering::Relaxed);
        for (field, v) in header.damage.iter().zip([rect.0, rect.1, rect.2, rect.3]) {
            field.store(v, Ordering::Relaxed);
        }
        let out = unsafe {
            std::slice::from_raw_parts_mut(self.ptr.add(HEADER_SIZE), self.len - HEADER_SIZE)
        };
        let (x0, x1) = (rect.0 as usize * 4, rect.2 as usize * 4);
        let row = self.width * 4;
        for y in rect.1 as usize..rect.3 as usize {
            let src = &pixels[y * stride + x0..y * stride + x1];
            let dst = &mut out[y * row + x0..y * row + x1];
            // Premultiplied RGBA over black is its RGB: XRGB8888 is B, G, R, X in memory.
            for (d, s) in dst.chunks_exact_mut(4).zip(src.chunks_exact(4)) {
                d.copy_from_slice(&[s[2], s[1], s[0], 255]);
            }
        }
        finish_write(header, seq);
        self.last = seq.wrapping_add(1);
    }
}
impl Drop for Frame {
    fn drop(&mut self) {
        unsafe {
            libc::munmap(self.ptr.cast(), self.len);
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    fn word(bytes: &[u8], i: usize) -> u32 {
        u32::from_ne_bytes(bytes[i * 4..i * 4 + 4].try_into().unwrap())
    }
    #[test]
    fn layout_and_sequence() {
        assert_eq!(std::mem::size_of::<Header>(), HEADER_SIZE);
        assert_eq!(std::mem::offset_of!(Header, sequence), 20);
        assert_eq!(std::mem::offset_of!(Header, base), 24);
        assert_eq!(std::mem::offset_of!(Header, damage), 28);
        let path =
            std::env::temp_dir().join(format!("flashlite-frame-test-{}", std::process::id()));
        let mut f = Frame::create(&path, 2, 2).unwrap();
        let px = [10, 20, 30, 255].repeat(4);
        f.write(&px, 8, Some((0, 0, 1, 1)));
        let bytes = std::fs::read(&path).unwrap();
        assert_eq!(&bytes[..4], b"BFW2");
        // The first frame is always whole, relative to nothing.
        assert_eq!((word(&bytes, 5), word(&bytes, 6)), (2, 0));
        assert_eq!([7, 8, 9, 10].map(|i| word(&bytes, i)), [0, 0, 2, 2]);
        assert_eq!(&bytes[48..52], &[30, 20, 10, 255]);
        // A later frame converts only its damage and names the frame it builds on.
        let mut px2 = px.clone();
        px2[12..16].copy_from_slice(&[1, 2, 3, 255]); // pixel (1, 1)
        px2[0..4].copy_from_slice(&[7, 7, 7, 255]); // pixel (0, 0), outside the damage
        f.write(&px2, 8, Some((1, 1, 2, 2)));
        let bytes = std::fs::read(&path).unwrap();
        assert_eq!((word(&bytes, 5), word(&bytes, 6)), (4, 2));
        assert_eq!([7, 8, 9, 10].map(|i| word(&bytes, i)), [1, 1, 2, 2]);
        assert_eq!(&bytes[48 + 12..48 + 16], &[3, 2, 1, 255]);
        assert_eq!(&bytes[48..52], &[30, 20, 10, 255]);
        // No change: no new frame.
        f.write(&px2, 8, Some((0, 0, 0, 0)));
        assert_eq!(word(&std::fs::read(&path).unwrap(), 5), 4);
        std::fs::remove_file(path).unwrap();
    }
}
