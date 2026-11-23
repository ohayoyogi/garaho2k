mod readback;
#[cfg(feature = "wayland")]
mod wayland;

use anyhow::{Context, Result, bail};
use ruffle_core::{
    FloatDuration, PlayerBuilder, limits::ExecutionLimit, tag_utils::movie_from_path,
};
use ruffle_render_wgpu::{
    backend::{WgpuRenderBackend, create_wgpu_instance, request_adapter_and_device},
    descriptors::Descriptors,
    target::TextureTarget,
    wgpu,
};
use std::{path::PathBuf, sync::Arc, time::Instant};

fn main() -> Result<()> {
    let mut args = std::env::args().skip(1);
    let (mut display, mut frames, mut dump, mut scale, mut path) =
        ("wayland".to_string(), None, None, 1u32, None);
    let mut stats = false;
    while let Some(arg) = args.next() {
        match arg.as_str() {
            "--display" => display = args.next().context("--display の値がありません")?,
            "--frames" => {
                frames = Some(
                    args.next()
                        .context("--frames の値がありません")?
                        .parse::<u32>()?,
                )
            }
            "--dump" => {
                dump = Some(PathBuf::from(
                    args.next().context("--dump の値がありません")?,
                ))
            }
            "--scale" => scale = args.next().context("--scale の値がありません")?.parse()?,
            "--stats" => stats = true,
            "--help" | "-h" => {
                println!(
                    "使い方: flashlite-player [--display wayland|none] [--scale 1|2] [--stats] [--frames N --dump DIR] FILE.swf"
                );
                return Ok(());
            }
            x if x.starts_with('-') => bail!("不明なオプション: {x}"),
            _ if path.is_none() => path = Some(arg),
            _ => bail!("ファイルは一つだけ指定してください"),
        }
    }
    if display != "none" && display != "wayland" {
        bail!("不明なディスプレイ: {display}");
    }
    if scale != 1 && scale != 2 {
        bail!("倍率は 1 または 2 を指定してください");
    }

    let path = path.context("SWF ファイルを指定してください")?;

    let start = Instant::now();
    let backends = wgpu::Backends::GL;
    let instance = create_wgpu_instance(backends, wgpu::BackendOptions::default(), None);
    let (adapter, device, queue) = futures::executor::block_on(request_adapter_and_device(
        backends,
        &instance,
        None,
        wgpu::PowerPreference::LowPower,
    ))
    .map_err(|e| anyhow::anyhow!(e.to_string()))?;
    eprintln!("描画装置: {}", adapter.get_info().name);
    let descriptors = Arc::new(Descriptors::new(instance, adapter, device, queue));
    let movie = movie_from_path(&path, None).map_err(|e| anyhow::anyhow!(e.to_string()))?;
    let fps = movie.frame_rate().to_f64();
    let width = (movie.width().to_pixels() * scale as f64).round() as u32;
    let height = (movie.height().to_pixels() * scale as f64).round() as u32;
    let mut target = TextureTarget::new(&descriptors.device, (width, height))
        .map_err(|e| anyhow::anyhow!(e.to_string()))?;
    target.buffer = None;
    let readback = readback::Readback::new(&descriptors.device, width, height);
    let mut rgba = vec![0u8; (width * height * 4) as usize];
    let player = PlayerBuilder::new()
        .with_renderer(
            WgpuRenderBackend::new(descriptors.clone(), target)
                .map_err(|e| anyhow::anyhow!(e.to_string()))?,
        )
        .with_autoplay(true)
        .with_movie(movie)
        .with_viewport_dimensions(width, height, scale as f64)
        .build();
    if display == "wayland" {
        #[cfg(feature = "wayland")]
        {
            let playback = player.clone();
            return wayland::run(
                player,
                fps,
                move |state, q| {
                    let mut p = playback.lock().unwrap();
                    p.preload(&mut ExecutionLimit::none());
                    p.tick(FloatDuration::from_secs(1.0 / fps.clamp(1.0, 120.0)));
                    p.render();
                    let renderer = <dyn std::any::Any>::downcast_mut::<
                        WgpuRenderBackend<TextureTarget>,
                    >(p.renderer_mut())
                    .context("描画装置を取得できません")?;
                    let texture = renderer.texture_target().get_texture();
                    readback.copy(
                        &descriptors.device,
                        &descriptors.queue,
                        &texture,
                        |pixels, stride| {
                            state.present(q, pixels, stride, width as usize, height as usize)
                        },
                    )?
                },
                stats,
            );
        }
        #[cfg(not(feature = "wayland"))]
        bail!("Wayland feature is disabled");
    }
    let frames = frames.context("--frames を指定してください")?;
    let dump = dump.context("--dump を指定してください")?;
    std::fs::create_dir_all(&dump)?;
    let mut render_time = std::time::Duration::ZERO;
    let mut stats_at = Instant::now();
    let mut interval_frames = 0u32;
    let mut interval_time = std::time::Duration::ZERO;
    let mut interval_max = std::time::Duration::ZERO;
    for i in 0..frames {
        let frame_start = Instant::now();
        let mut p = player.lock().unwrap();
        p.preload(&mut ExecutionLimit::none());
        p.tick(FloatDuration::from_secs(1.0 / fps.clamp(1.0, 120.0)));
        p.render();
        let renderer =
            <dyn std::any::Any>::downcast_mut::<WgpuRenderBackend<TextureTarget>>(p.renderer_mut())
                .context("描画装置を取得できません")?;
        let texture = renderer.texture_target().get_texture();
        readback.copy(
            &descriptors.device,
            &descriptors.queue,
            &texture,
            |pixels, stride| {
                for (dst, src) in rgba
                    .chunks_exact_mut(width as usize * 4)
                    .zip(pixels.chunks_exact(stride))
                {
                    dst.copy_from_slice(&src[..width as usize * 4]);
                }
            },
        )?;
        let elapsed = frame_start.elapsed();
        render_time += elapsed;
        interval_time += elapsed;
        interval_max = interval_max.max(elapsed);
        interval_frames += 1;
        if stats && stats_at.elapsed().as_secs() >= 10 {
            eprintln!(
                "fps {:.1}, frame mean {:.2} ms, max {:.2} ms, {}",
                interval_frames as f64 / stats_at.elapsed().as_secs_f64(),
                interval_time.as_secs_f64() * 1000.0 / interval_frames as f64,
                interval_max.as_secs_f64() * 1000.0,
                rss()
            );
            interval_frames = 0;
            interval_time = std::time::Duration::ZERO;
            interval_max = std::time::Duration::ZERO;
            stats_at = Instant::now();
        }
        // PNG stores straight alpha; the render target is premultiplied.
        for pixel in rgba.chunks_exact_mut(4) {
            let a = u32::from(pixel[3]);
            if a != 0 && a != 255 {
                for c in &mut pixel[..3] {
                    *c = (u32::from(*c) * 255 / a).min(255) as u8;
                }
            }
        }
        image::save_buffer(
            dump.join(format!("{i:04}.png")),
            &rgba,
            width,
            height,
            image::ColorType::Rgba8,
        )?;
    }
    eprintln!(
        "{} フレーム、動画 {:.2} fps、経過 {:.2} 秒",
        frames,
        fps,
        start.elapsed().as_secs_f64()
    );
    if stats && frames > 0 {
        eprintln!(
            "描画と読み戻し平均 {:.2} ms/frame、RSS {}",
            render_time.as_secs_f64() * 1000.0 / frames as f64,
            rss()
        );
    }
    Ok(())
}

fn rss() -> String {
    std::fs::read_to_string("/proc/self/status")
        .ok()
        .and_then(|s| {
            s.lines()
                .find(|l| l.starts_with("VmRSS:"))
                .map(str::to_owned)
        })
        .unwrap_or_else(|| "不明".into())
}
