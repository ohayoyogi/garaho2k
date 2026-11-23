use anyhow::{Context, Result, bail};
use ruffle_core::{PlayerBuilder, limits::ExecutionLimit, tag_utils::movie_from_path};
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
            "--stats" => {}
            "--help" | "-h" => {
                println!(
                    "使い方: flashlite-player --display none --frames N --dump DIR [--scale 1|2] FILE.swf"
                );
                return Ok(());
            }
            x if x.starts_with('-') => bail!("不明なオプション: {x}"),
            _ if path.is_none() => path = Some(arg),
            _ => bail!("ファイルは一つだけ指定してください"),
        }
    }
    if display != "none" {
        bail!("Wayland 表示は未実装です");
    }
    if scale != 1 && scale != 2 {
        bail!("倍率は 1 または 2 を指定してください");
    }
    let frames = frames.context("--frames を指定してください")?;
    let dump = dump.context("--dump を指定してください")?;
    let path = path.context("SWF ファイルを指定してください")?;
    std::fs::create_dir_all(&dump)?;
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
    let target = TextureTarget::new(&descriptors.device, (width, height))
        .map_err(|e| anyhow::anyhow!(e.to_string()))?;
    let player = PlayerBuilder::new()
        .with_renderer(
            WgpuRenderBackend::new(descriptors, target)
                .map_err(|e| anyhow::anyhow!(e.to_string()))?,
        )
        .with_movie(movie)
        .with_viewport_dimensions(width, height, scale as f64)
        .build();
    for i in 0..frames {
        let mut p = player.lock().unwrap();
        p.preload(&mut ExecutionLimit::none());
        p.run_frame();
        p.render();
        let renderer =
            <dyn std::any::Any>::downcast_mut::<WgpuRenderBackend<TextureTarget>>(p.renderer_mut())
                .unwrap();
        renderer
            .capture_frame()
            .context("フレームの読み戻しに失敗しました")?
            .save(dump.join(format!("{i:04}.png")))?;
    }
    eprintln!(
        "{} フレーム、動画 {:.2} fps、経過 {:.2} 秒",
        frames,
        fps,
        start.elapsed().as_secs_f64()
    );
    Ok(())
}
