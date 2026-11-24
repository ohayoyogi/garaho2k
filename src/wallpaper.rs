use anyhow::{Context, Result, ensure};
use std::{
    fs::OpenOptions,
    os::fd::AsRawFd,
    path::Path,
    sync::atomic::{AtomicU32, Ordering},
};

// Native little-endian fields shared with the shell. Sequence is naturally aligned.
#[repr(C)]
struct Header {
    magic: [u8; 4],
    width: u32,
    height: u32,
    stride: u32,
    format: u32,
    sequence: AtomicU32,
}
const HEADER_SIZE: usize = 24;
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
                magic: *b"BFW1",
                width,
                height,
                stride: width * 4,
                format: 1,
                sequence: AtomicU32::new(0),
            });
        }
        Ok(Self {
            ptr,
            len,
            width: width as usize,
            height: height as usize,
        })
    }
    pub fn write(&mut self, pixels: &[u8], stride: usize) {
        let header = unsafe { &*self.ptr.cast::<Header>() };
        let seq = begin_write(header);
        let out = unsafe {
            std::slice::from_raw_parts_mut(self.ptr.add(HEADER_SIZE), self.len - HEADER_SIZE)
        };
        flashlite_player::pixels::premultiplied_rgba_to_xrgb(
            pixels,
            self.width,
            self.height,
            stride,
            1,
            out,
            self.width * 4,
        );
        finish_write(header, seq);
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
    #[test]
    fn layout_and_sequence() {
        assert_eq!(std::mem::size_of::<Header>(), HEADER_SIZE);
        assert_eq!(std::mem::offset_of!(Header, sequence), 20);
        let h = Header {
            magic: *b"BFW1",
            width: 1,
            height: 1,
            stride: 4,
            format: 1,
            sequence: AtomicU32::new(0),
        };
        let seq = begin_write(&h);
        assert_eq!(h.sequence.load(Ordering::Acquire), 1);
        finish_write(&h, seq);
        assert_eq!(h.sequence.load(Ordering::Acquire), 2);
        let path =
            std::env::temp_dir().join(format!("flashlite-frame-test-{}", std::process::id()));
        let mut f = Frame::create(&path, 1, 1).unwrap();
        f.write(&[10, 20, 30, 255], 4);
        let bytes = std::fs::read(&path).unwrap();
        assert_eq!(&bytes[..4], b"BFW1");
        assert_eq!(u32::from_ne_bytes(bytes[20..24].try_into().unwrap()), 2);
        assert_eq!(&bytes[24..], &[30, 20, 10, 255]);
        std::fs::remove_file(path).unwrap();
    }
}
