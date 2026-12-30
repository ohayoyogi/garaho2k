// SPDX-License-Identifier: MIT OR Apache-2.0
use anyhow::{Context, Result};
use ruffle_render::backend::RenderBackend;
use ruffle_render_tinyskia::TinySkiaRenderBackend;
use ruffle_render_wgpu::{
    backend::WgpuRenderBackend, descriptors::Descriptors, target::TextureTarget, wgpu,
};
use std::sync::Arc;

/// Where finished frames come from: an OpenGL texture read back through a buffer, or
/// tiny-skia's pixmap in memory (no copy). Either way premultiplied RGBA rows.
pub enum Frames {
    Gl {
        descriptors: Arc<Descriptors>,
        readback: Readback,
    },
    Cpu,
}

impl Frames {
    /// Stage rectangles (x0, y0, x1, y1) the last render changed, or None if unknown
    /// (the GL renderer redraws everything).
    pub fn damage(&self, renderer: &dyn RenderBackend) -> Option<Vec<(u32, u32, u32, u32)>> {
        match self {
            Frames::Gl { .. } => None,
            Frames::Cpu => {
                let renderer =
                    <dyn std::any::Any>::downcast_ref::<TinySkiaRenderBackend>(renderer)?;
                Some(
                    renderer
                        .damage()
                        .iter()
                        .map(|r| (r.x0 as u32, r.y0 as u32, r.x1 as u32, r.y1 as u32))
                        .collect(),
                )
            }
        }
    }

    /// The bounding box of `damage`, (0, 0, 0, 0) when empty.
    pub fn union(damage: &[(u32, u32, u32, u32)]) -> (u32, u32, u32, u32) {
        damage
            .iter()
            .copied()
            .reduce(|a, b| (a.0.min(b.0), a.1.min(b.1), a.2.max(b.2), a.3.max(b.3)))
            .unwrap_or((0, 0, 0, 0))
    }

    pub fn read<R>(
        &mut self,
        renderer: &mut dyn RenderBackend,
        use_pixels: impl FnOnce(&[u8], usize) -> R,
    ) -> Result<R> {
        match self {
            Frames::Gl {
                descriptors,
                readback,
            } => {
                let renderer =
                    <dyn std::any::Any>::downcast_mut::<WgpuRenderBackend<TextureTarget>>(renderer)
                        .context("描画装置を取得できません")?;
                let texture = renderer.texture_target().get_texture();
                // The viewport was resized (native resolution follows the window).
                if (texture.width(), texture.height())
                    != (readback.size.width, readback.size.height)
                {
                    *readback =
                        Readback::new(&descriptors.device, texture.width(), texture.height());
                }
                readback.copy(
                    &descriptors.device,
                    &descriptors.queue,
                    &texture,
                    use_pixels,
                )
            }
            Frames::Cpu => {
                let renderer =
                    <dyn std::any::Any>::downcast_ref::<TinySkiaRenderBackend>(&*renderer)
                        .context("描画装置を取得できません")?;
                let pixmap = renderer.pixmap();
                Ok(use_pixels(pixmap.data(), pixmap.width() as usize * 4))
            }
        }
    }
}

/// Reusable GPU-to-CPU transfer buffer. Rows retain wgpu's required alignment.
pub struct Readback {
    buffer: wgpu::Buffer,
    stride: u32,
    size: wgpu::Extent3d,
    mapped: std::sync::Arc<std::sync::atomic::AtomicU8>,
}

impl Readback {
    pub fn new(device: &wgpu::Device, width: u32, height: u32) -> Self {
        let stride = aligned_stride(width);
        let size = wgpu::Extent3d {
            width,
            height,
            depth_or_array_layers: 1,
        };
        let buffer = device.create_buffer(&wgpu::BufferDescriptor {
            label: Some("frame readback"),
            size: u64::from(stride) * u64::from(height),
            usage: wgpu::BufferUsages::COPY_DST | wgpu::BufferUsages::MAP_READ,
            mapped_at_creation: false,
        });
        Self {
            buffer,
            stride,
            size,
            mapped: std::sync::Arc::new(std::sync::atomic::AtomicU8::new(0)),
        }
    }

    pub fn copy<R>(
        &self,
        device: &wgpu::Device,
        queue: &wgpu::Queue,
        texture: &wgpu::Texture,
        use_pixels: impl FnOnce(&[u8], usize) -> R,
    ) -> Result<R> {
        let mut encoder = device.create_command_encoder(&wgpu::CommandEncoderDescriptor::default());
        encoder.copy_texture_to_buffer(
            wgpu::TexelCopyTextureInfo {
                texture,
                mip_level: 0,
                origin: wgpu::Origin3d::ZERO,
                aspect: wgpu::TextureAspect::All,
            },
            wgpu::TexelCopyBufferInfo {
                buffer: &self.buffer,
                layout: wgpu::TexelCopyBufferLayout {
                    offset: 0,
                    bytes_per_row: Some(self.stride),
                    rows_per_image: None,
                },
            },
            self.size,
        );
        let submission = queue.submit(Some(encoder.finish()));
        let slice = self.buffer.slice(..);
        use std::sync::atomic::Ordering;
        self.mapped.store(0, Ordering::Relaxed);
        let status = self.mapped.clone();
        slice.map_async(wgpu::MapMode::Read, move |result| {
            status.store(if result.is_ok() { 1 } else { 2 }, Ordering::Release);
        });
        device
            .poll(wgpu::PollType::Wait {
                submission_index: Some(submission),
                timeout: None,
            })
            .context("GPU の待機に失敗しました")?;
        anyhow::ensure!(
            self.mapped.load(Ordering::Acquire) == 1,
            "GPU の読み戻しに失敗しました"
        );
        let mapped = slice
            .get_mapped_range()
            .context("GPU の読み戻しに失敗しました")?;
        let result = use_pixels(&mapped, self.stride as usize);
        drop(mapped);
        self.buffer.unmap();
        Ok(result)
    }
}

fn aligned_stride(width: u32) -> u32 {
    (width * 4).div_ceil(wgpu::COPY_BYTES_PER_ROW_ALIGNMENT) * wgpu::COPY_BYTES_PER_ROW_ALIGNMENT
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn aligns_rows_for_wgpu() {
        assert_eq!(aligned_stride(1), 256);
        assert_eq!(aligned_stride(64), 256);
        assert_eq!(aligned_stride(65), 512);
    }
}
