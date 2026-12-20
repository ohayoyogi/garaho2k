#[cfg(feature = "alsa")]
mod audio;
#[cfg(feature = "alsa")]
mod audio_suppression;
mod flashvars;
mod readback;
mod wallpaper;
#[cfg(feature = "wayland")]
mod wayland;

use anyhow::{Context, Result, bail};
use flashlite_player::{device, flashlite, input};
use ruffle_core::{
    FloatDuration, PlayerBuilder, limits::ExecutionLimit, tag_utils::movie_from_path,
};
use ruffle_render::backend::RenderBackend;
use ruffle_render_tinyskia::TinySkiaRenderBackend;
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
    let mut flashvars = None;
    let mut wallpaper_path: Option<PathBuf> = None;
    let mut wallpaper_size: Option<(u32, u32)> = None;
    let mut wallpaper_fps = 12u32;
    let mut profile_choice = flashlite::ProfileChoice::Auto;
    let mut audio = if cfg!(feature = "alsa") { "alsa" } else { "none" }.to_string();
    let mut quality: Option<ruffle_render::quality::StageQuality> = None;
    // Flash Lite 1.x content from Japanese phones keeps SWF 5 and older text in
    // Shift_JIS; the desktop players used the system code page.
    let mut legacy_sjis = true;
    // cpu: tiny-skia straight into memory. gl: wgpu on OpenGL (llvmpipe, or the A304
    // with FLASHLITE_GPU=1 through flashlite-run).
    let mut cpu_render: Option<bool> = std::env::var("FLASHLITE_RENDERER").ok().map(|r| r == "cpu");
    // native: in a Wayland window, draw at the buffer's device pixels (Ruffle fits the
    // stage). stage: draw at the stage size (x --scale) and scale it up when presenting,
    // cheaper for heavy SWFs. auto (the default): native, but lower the resolution (down
    // to the stage size) while frames take longer than the SWF's frame rate allows, so a
    // heavy game keeps its speed and its keys stay responsive.
    let (mut native, mut adaptive) = match std::env::var("FLASHLITE_RESOLUTION").as_deref() {
        Ok("stage") => (false, false),
        Ok("native") => (true, false),
        Ok("auto") | Ok("") | Err(_) => (true, true),
        Ok(x) => {
            eprintln!("FLASHLITE_RESOLUTION は auto|native|stage です（auto で続けます）: {x}");
            (true, true)
        }
    };
    while let Some(arg) = args.next() {
        match arg.as_str() {
            "--flashvars" => {
                flashvars = Some(args.next().context("--flashvars の値がありません")?);
            }
            "--legacy-encoding" => {
                legacy_sjis = match args
                    .next()
                    .context("--legacy-encoding の値がありません")?
                    .as_str()
                {
                    "sjis" | "shift_jis" => true,
                    "cp1252" | "latin1" => false,
                    x => bail!("--legacy-encoding は sjis|cp1252 です: {x}"),
                }
            }
            "--wallpaper" => {
                wallpaper_path = Some(args.next().context("--wallpaper の値がありません")?.into());
                display = "none".into();
            }
            "--size" => {
                let size = args.next().context("--size の値がありません")?;
                let (w, h) = size
                    .split_once('x')
                    .context("画面サイズは幅x高さで指定してください")?;
                wallpaper_size = Some((w.parse()?, h.parse()?));
            }
            "--fps" => {
                wallpaper_fps = args.next().context("--fps の値がありません")?.parse()?;
                ensure_fps(wallpaper_fps)?;
            }
            "--renderer" => {
                cpu_render = Some(
                    match args.next().context("--renderer の値がありません")?.as_str() {
                        "cpu" => true,
                        "gl" => false,
                        x => bail!("--renderer は cpu|gl です: {x}"),
                    },
                )
            }
            "--resolution" => {
                (native, adaptive) = match args
                    .next()
                    .context("--resolution の値がありません")?
                    .as_str()
                {
                    "native" => (true, false),
                    "auto" => (true, true),
                    "stage" => (false, false),
                    x => bail!("--resolution は auto|native|stage です: {x}"),
                }
            }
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
            "--profile" => {
                profile_choice = args
                    .next()
                    .context("--profile の値がありません")?
                    .parse()
                    .map_err(|e: String| anyhow::anyhow!(e))?
            }
            "--audio" => audio = args.next().context("--audio の値がありません")?,
            "--quality" => {
                let q = args.next().context("--quality の値がありません")?;
                quality = Some(
                    q.parse::<ruffle_render::quality::StageQuality>()
                        .map_err(|_| anyhow::anyhow!("--quality は low|medium|high です"))?,
                );
            }
            "--help" | "-h" => {
                println!(
                    "使い方: flashlite-player [--display wayland|none] [--scale 1|2] [--profile auto|fl11|fl21|fl30|none] [--audio none|alsa[:DEVICE]] [--quality low|medium|high] [--renderer gl|cpu] [--resolution auto|native|stage] [--legacy-encoding sjis|cp1252] [--stats] [--frames N --dump DIR] [--flashvars QUERY] FILE.swf\n\
                     --audio: 既定は ALSA default（alsa 機能なしのビルド、または待受では無音）。\n\
                     --flashvars QUERY: URL エンコード済みの名前と値（a=1&b=2）。SWF 本体の文字列と同じく、\n\
                       SWF 5 以下は Shift_JIS（--legacy-encoding cp1252 なら UTF-8）、SWF 6 以上は UTF-8。"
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

    ruffle_core::swf::SwfStr::set_legacy_shift_jis(legacy_sjis);
    let path = path.context("SWF ファイルを指定してください")?;

    if wallpaper_path.is_some() {
        // Die if the shell has already disappeared or subsequently exits.
        let parent = unsafe { libc::getppid() };
        unsafe {
            // SIGKILL, not SIGTERM: the shell keeps this process SIGSTOPped while the standby
            // is still, and a stopped process would hold SIGTERM (and the shell's log pipe).
            libc::prctl(libc::PR_SET_PDEATHSIG, libc::SIGKILL);
        }
        if parent == 1 || unsafe { libc::getppid() } != parent {
            bail!("親プロセスが終了しました");
        }
        unsafe {
            std::env::set_var("LIBGL_ALWAYS_SOFTWARE", "1");
            std::env::set_var("EGL_PLATFORM", "surfaceless");
            std::env::remove_var("MESA_LOADER_DRIVER_OVERRIDE");
            std::env::remove_var("FD_MESA_DEBUG");
        }
        audio = "none".into();
        scale = 1;
        quality = Some(quality.unwrap_or(ruffle_render::quality::StageQuality::Low));
    }
    let audio_backend = make_audio(&audio, display == "none")?;
    let audio_enabled = audio_backend.is_some();
    // An explicit quality (--quality, or [flash] quality= in shell.ini, which the settings
    // app writes) is the user's choice: it is kept even when the content sets its own.
    // Precedence: --quality, then the quality key's choice for this SWF, then the setting.
    let quality_key = level_store::key(std::path::Path::new(&path));
    if quality.is_none() && wallpaper_path.is_none() {
        quality = level_store::load_quality(&quality_key).or_else(prefs::app_quality);
    }
    let locked_quality = quality;
    let start = Instant::now();
    let mut movie = movie_from_path(&path, None).map_err(|e| anyhow::anyhow!(e.to_string()))?;
    if let Some(vars) = flashvars {
        let encoding = flashvars::encoding(movie.encoding());
        movie.append_parameters(flashvars::parse(&vars, encoding));
    }
    let fps = movie.frame_rate().to_f64();
    let swf_version = movie.version();
    #[cfg_attr(not(feature = "wayland"), allow(unused_variables))]
    let (stage_width, stage_height) = (movie.width().to_pixels(), movie.height().to_pixels());
    let movie_width = (movie.width().to_pixels() * scale as f64).round() as u32;
    let movie_height = (movie.height().to_pixels() * scale as f64).round() as u32;
    let (width, height) = if wallpaper_path.is_some() {
        wallpaper_size.context("--size を指定してください")?
    } else {
        (movie_width, movie_height)
    };
    if width == 0 || height == 0 || width > 4096 || height > 4096 {
        bail!("画面サイズが不正です");
    }
    // CPU by default. On the phone (Cortex-A7, 2026-11-24) llvmpipe took 3-4x longer per
    // frame on games and 5-9x the CPU time, and 4x the memory (114 vs 29 MB RSS).
    let cpu_render = cpu_render.unwrap_or(true);
    let (renderer, mut frames_source): (Box<dyn RenderBackend>, readback::Frames) = if cpu_render {
        eprintln!("描画装置: tiny-skia (CPU)");
        (
            Box::new(TinySkiaRenderBackend::new(width, height)),
            readback::Frames::Cpu,
        )
    } else {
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
        let mut target = TextureTarget::new(&descriptors.device, (width, height))
            .map_err(|e| anyhow::anyhow!(e.to_string()))?;
        target.buffer = None;
        let readback = readback::Readback::new(&descriptors.device, width, height);
        (
            Box::new(
                WgpuRenderBackend::new(descriptors.clone(), target)
                    .map_err(|e| anyhow::anyhow!(e.to_string()))?,
            ),
            readback::Frames::Gl {
                descriptors,
                readback,
            },
        )
    };
    let mut rgba = vec![0u8; (width * height * 4) as usize];
    let profile_choice = flashlite::resolve(profile_choice, swf_version);
    let requests = flashlite::SharedRequests::default();
    let mut builder = PlayerBuilder::new();
    #[cfg_attr(not(feature = "wayland"), allow(unused_variables))]
    let flash_lite = profile_choice != flashlite::ProfileChoice::None;
    if let Some(profile) = flashlite::profile(profile_choice, audio_enabled) {
        eprintln!(
            "Flash Lite: {profile_choice:?}（SWF {swf_version}）、$version {}",
            profile.version
        );
        // Standby Flash draws its own clock and battery/signal bars with fscommand2
        // (GetTimeHours, GetBatteryLevel, ...), so wallpaper mode keeps the provider.
        builder = builder
            .with_flash_lite(profile)
            .with_fs_command2_provider(Box::new(flashlite::Provider::new(
                device::Kyf31Device::new(),
                requests.clone(),
            )));
    }
    #[cfg(feature = "alsa")]
    if let Some(a) = audio_backend {
        builder = builder.with_audio(a);
    }
    if wallpaper_path.is_some() {
        builder = builder
            .with_allow_networking(ruffle_core::config::NetworkingAccessMode::None)
            .with_letterbox(ruffle_core::config::Letterbox::On);
    }
    // Only a Wayland window has a size of its own to follow.
    let native = native && display == "wayland";
    if native {
        // The viewport takes the window's aspect: black bars around the stage, as the
        // stage-size path draws them when presenting.
        builder = builder.with_letterbox(ruffle_core::config::Letterbox::On);
    }
    let player = builder
        .with_boxed_renderer(renderer)
        .with_autoplay(true)
        .with_quality(quality.unwrap_or(ruffle_render::quality::StageQuality::High))
        .with_movie(movie)
        .with_viewport_dimensions(width, height, scale as f64)
        .build();
    register_device_fonts(&player);
    // There is no pointer: the core otherwise keeps a mouse at (0, 0) over the stage, and a
    // button there gets rollOver whenever it appears. drop_150 pauses on rollOver of a
    // full-stage button, so closing its menu reopened it at once.
    player.lock().unwrap().set_mouse_in_stage(false);
    if display == "wayland" {
        #[cfg(feature = "wayland")]
        {
            let playback = player.clone();
            // FLASHLITE_PROFILE=1: mean time per stage every 100 frames (tick = ActionScript
            // and timeline, render = draw calls, gpu = rasterise + readback wait, present =
            // conversion into the shm buffer).
            let profile = std::env::var_os("FLASHLITE_PROFILE").is_some();
            let mut acc = [std::time::Duration::ZERO; 4];
            let mut n = 0u32;
            // Size the renderer currently draws at.
            let (mut vw, mut vh) = (width, height);
            // auto: the share of the window's pixels drawn (1 = native), never below the
            // stage size, and the cost of recent frames against the frame interval.
            // A SWF starts at the level it ended at last time, so a heavy game does not
            // begin with a second of slow full-resolution frames.
            let level_key = level_store::key(std::path::Path::new(&path));
            let mut level = if adaptive {
                level_store::load(&level_key).unwrap_or(1.0)
            } else {
                1.0
            };
            let mut saved_level = level;
            let mut clock = flashlite_player::pacing::FrameClock::new(fps);
            let mut target = (0u32, 0u32);
            let mut window = (0u32, std::time::Duration::ZERO);
            let budget = std::time::Duration::from_secs_f64(1.0 / fps.clamp(1.0, 120.0));
            if native {
                eprintln!(
                    "描画解像度: {}（ウィンドウの実画素）",
                    if adaptive { "auto" } else { "native" }
                );
            } else {
                eprintln!("描画解像度: stage {width}x{height}");
            }
            return wayland::run(
                player,
                fps,
                move |state, q| {
                    let t0 = Instant::now();
                    let mut p = playback.lock().unwrap();
                    let (bw, bh) = state.buffer_size();
                    // The lowest level draws the stage at its own size.
                    let floor = ((stage_width / bw as f64).max(stage_height / bh as f64)).min(1.0);
                    let want = (
                        ((bw as f64 * level.max(floor)).round() as u32).clamp(1, bw),
                        ((bh as f64 * level.max(floor)).round() as u32).clamp(1, bh),
                    );
                    if native && want != target {
                        // First frame, configure, scale or level change. The renderer drops
                        // its previous frame on a resize, so the next render is a full one;
                        // present() scales a smaller frame up to the buffer.
                        target = want;
                        window = (0, std::time::Duration::ZERO);
                        (vw, vh) = want;
                        let fit = (vw as f64 / stage_width).min(vh as f64 / stage_height);
                        p.set_viewport_dimensions(ruffle_render::backend::ViewportDimensions {
                            width: vw,
                            height: vh,
                            // NoScale content is drawn at the same size as ShowAll.
                            scale_factor: fit,
                        });
                        eprintln!(
                            "描画解像度: {vw}x{vh}（ステージ {stage_width}x{stage_height} を {fit:.3} 倍）"
                        );
                    }
                    p.preload(&mut ExecutionLimit::none());
                    let real = p.time_since_start().as_secs_f64() * 1000.0;
                    p.set_timer_override(Some(clock.advance(real)));
                    p.tick(FloatDuration::from_secs(1.0 / fps.clamp(1.0, 120.0)));
                    let t1 = Instant::now();
                    // Ruffle knows when the stage did not change (a still title screen, a
                    // paused game): skip the draw, readback and copy, like Flash Player.
                    // A resized window still needs the last frame converted again.
                    let draw = p.needs_render();
                    if !draw && !state.needs_present(vw as usize, vh as usize) {
                        state.skip();
                        return Ok(false);
                    }
                    if draw {
                        p.render();
                    }
                    let t2 = Instant::now();
                    let mut t3 = t2;
                    let damage = if draw {
                        frames_source.damage(p.renderer_mut())
                    } else {
                        Some(Vec::new())
                    };
                    let shown = frames_source.read(p.renderer_mut(), |pixels, stride| {
                        t3 = Instant::now();
                        state.present(
                            q,
                            pixels,
                            stride,
                            vw as usize,
                            vh as usize,
                            damage.as_deref(),
                        )
                    })?;
                    if adaptive && draw {
                        // A frame drawn after a resize is a full one: not counted.
                        let cost = t0.elapsed();
                        window.0 += 1;
                        if window.0 > 1 {
                            window.1 += cost;
                        }
                        if window.0 == 13 {
                            let mean = window.1 / 12;
                            let floor =
                                ((stage_width / bw as f64).max(stage_height / bh as f64)).min(1.0);
                            // The cost grows with the area, the square of the level: step to
                            // the level that should take 80% of the interval.
                            let ratio = budget.as_secs_f64() * 0.8 / mean.as_secs_f64().max(1e-6);
                            if mean > budget.mul_f64(0.85) && level > floor {
                                level = (level * ratio.sqrt()).max(floor);
                            } else if mean < budget.mul_f64(0.4) && level < 1.0 {
                                level = (level * ratio.sqrt().min(1.25)).min(1.0);
                            }
                            if (level - saved_level).abs() > 0.01 {
                                level_store::save(&level_key, level);
                                saved_level = level;
                            }
                            if level != 1.0 || mean > budget.mul_f64(0.85) {
                                eprintln!(
                                    "描画解像度: 1 フレーム {:.1} ms（間隔 {:.1} ms）、倍率 {:.2}",
                                    mean.as_secs_f64() * 1e3,
                                    budget.as_secs_f64() * 1e3,
                                    level.max(floor)
                                );
                            }
                            window = (0, std::time::Duration::ZERO);
                        }
                    }
                    if profile {
                        let t4 = Instant::now();
                        for (a, d) in acc.iter_mut().zip([t1 - t0, t2 - t1, t3 - t2, t4 - t3]) {
                            *a += d;
                        }
                        n += 1;
                        if n == 100 {
                            let ms = |d: std::time::Duration| d.as_secs_f64() * 10.0;
                            eprintln!(
                                "profile ms/frame: tick {:.1} render {:.1} gpu {:.1} present {:.1}",
                                ms(acc[0]),
                                ms(acc[1]),
                                ms(acc[2]),
                                ms(acc[3])
                            );
                            acc = [std::time::Duration::ZERO; 4];
                            n = 0;
                        }
                    }
                    shown
                },
                stats,
                requests,
                flash_lite,
                locked_quality,
                quality_key,
            );
        }
        #[cfg(not(feature = "wayland"))]
        bail!("Wayland feature is disabled");
    }
    if let Some(path) = wallpaper_path {
        let mut frame = wallpaper::Frame::create(&path, width, height)?;
        let period = std::time::Duration::from_secs_f64(1.0 / wallpaper_fps as f64);
        loop {
            let start = Instant::now();
            let mut p = player.lock().unwrap();
            p.preload(&mut ExecutionLimit::none());
            p.tick(FloatDuration::from_secs(period.as_secs_f64()));
            keep_quality(&mut p, locked_quality);
            if p.needs_render() {
                p.render();
                let damage = frames_source
                    .damage(p.renderer_mut())
                    .map(|d| readback::Frames::union(&d));
                frames_source.read(p.renderer_mut(), |pixels, stride| {
                    frame.write(pixels, stride, damage)
                })?;
            }
            drop(p);
            std::thread::sleep(period.saturating_sub(start.elapsed()));
        }
    }
    let frames = frames.context("--frames を指定してください")?;
    // Keep the no-audio benchmark unpaced. With audio, the ALSA callback needs
    // wall time to consume the samples while the SWF advances.
    let frame_seconds = 1.0 / fps.clamp(1.0, 120.0);
    let frame_interval = std::time::Duration::from_secs_f64(frame_seconds);
    if let Some(dump) = &dump {
        std::fs::create_dir_all(dump)?;
    }
    let mut render_time = std::time::Duration::ZERO;
    let mut stats_at = Instant::now();
    let mut interval_frames = 0u32;
    let mut interval_time = std::time::Duration::ZERO;
    let mut interval_max = std::time::Duration::ZERO;
    // FLASHLITE_KEYS="FRAME:KEY,..." presses handset keys in a headless run, for tests:
    // a key goes down before FRAME is run and up before the next one. Keys are 0-9, *, #,
    // U/D/L/R (D-pad), S (select), [ and ] (soft keys).
    let script = std::env::var("FLASHLITE_KEYS")
        .map(|v| input::key_script(&v))
        .unwrap_or_default();
    for i in 0..frames {
        let frame_start = Instant::now();
        let mut p = player.lock().unwrap();
        for &(at, key) in &script {
            if at == i {
                p.handle_phone_key(key, true);
            } else if at + 1 == i {
                p.handle_phone_key(key, false);
            }
        }
        p.preload(&mut ExecutionLimit::none());
        p.tick(FloatDuration::from_secs(frame_seconds));
        keep_quality(&mut p, locked_quality);
        p.render();
        frames_source.read(p.renderer_mut(), |pixels, stride| {
            for (dst, src) in rgba
                .chunks_exact_mut(width as usize * 4)
                .zip(pixels.chunks_exact(stride))
            {
                dst.copy_from_slice(&src[..width as usize * 4]);
            }
        })?;
        drop(p);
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
        if let Some(dump) = &dump {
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
        if audio_enabled {
            let remaining = (frame_start + frame_interval).saturating_duration_since(Instant::now());
            wait_for_events(&player, &mut [UNUSED_FD], Some(remaining))?;
        }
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

const UNUSED_FD: libc::pollfd = libc::pollfd {
    fd: -1,
    events: libc::POLLIN,
    revents: 0,
};

/// Reserve the last pollfd for audio. Reuse the original frame/input deadline
/// across audio-only wakeups, including an indefinite compositor wait.
fn wait_for_events(
    _player: &std::sync::Mutex<ruffle_core::Player>,
    fds: &mut [libc::pollfd],
    timeout: Option<std::time::Duration>,
) -> std::io::Result<()> {
    let start = Instant::now();
    let audio_slot = fds.len() - 1;
    loop {
        #[cfg(feature = "alsa")]
        let (fd, audio_wait) = audio::prepare_wait(&mut _player.lock().unwrap());
        #[cfg(not(feature = "alsa"))]
        let (fd, audio_wait) = (-1, None);
        fds[audio_slot].fd = fd;
        let remaining = timeout.map(|t| t.saturating_sub(start.elapsed()));
        let wait = remaining.into_iter().chain(audio_wait).min();
        let ms = wait.map_or(-1, |d| {
            d.as_nanos().div_ceil(1_000_000).min(i32::MAX as u128) as i32
        });
        let n = unsafe { libc::poll(fds.as_mut_ptr(), fds.len() as _, ms) };
        if n < 0 {
            let error = std::io::Error::last_os_error();
            if error.kind() == std::io::ErrorKind::Interrupted {
                continue;
            }
            return Err(error);
        }
        if fds[..audio_slot].iter().any(|fd| fd.revents != 0)
            || timeout.is_some_and(|t| start.elapsed() >= t)
        {
            return Ok(());
        }
    }
}

#[cfg(feature = "alsa")]
fn make_audio(spec: &str, pace_headless: bool) -> Result<Option<audio::AlsaAudio>> {
    match spec {
        "none" => Ok(None),
        s if s == "alsa" || s.starts_with("alsa:") => {
            let dev = s.strip_prefix("alsa:").unwrap_or("default");
            Ok(Some(audio::AlsaAudio::new(
                dev,
                pace_headless,
                audio_suppression::AudioSuppression::start(),
            )))
        }
        s => bail!("不明な音声出力: {s}"),
    }
}

#[cfg(not(feature = "alsa"))]
fn make_audio(spec: &str, _pace_headless: bool) -> Result<Option<()>> {
    match spec {
        "none" => Ok(None),
        s if s == "alsa" || s.starts_with("alsa:") => {
            eprintln!("音声: alsa 機能なしでビルドされています（無音）");
            Ok(None)
        }
        s => bail!("不明な音声出力: {s}"),
    }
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

fn ensure_fps(fps: u32) -> Result<()> {
    if !(1..=30).contains(&fps) {
        bail!("fps は 1〜30 で指定してください");
    }
    Ok(())
}

/// Device text (`_sans`, `_ゴシック`, text fields without a font) from the phone's Noto
/// Sans CJK JP: Ruffle's built-in fallback font has no Japanese. The file is mapped, so
/// only the glyphs in use are read. FLASHLITE_DEVICE_FONT=PATH[:INDEX] overrides it.
fn register_device_fonts(player: &std::sync::Arc<std::sync::Mutex<ruffle_core::Player>>) {
    use ruffle_core::backend::ui::FontDefinition;
    use ruffle_core::font::{DefaultFont, FontFileData};
    let setting = std::env::var("FLASHLITE_DEVICE_FONT")
        // Noto Sans Mono CJK JP: phone fonts have half-width letters half an em wide, and
        // content lines text up with spaces on that assumption.
        .unwrap_or_else(|_| "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc:5".into());
    let (path, index) = match setting.rsplit_once(':') {
        Some((p, i)) if i.parse::<u32>().is_ok() => (p.to_string(), i.parse().unwrap()),
        _ => (setting.clone(), 0),
    };
    let Ok(file) = std::fs::File::open(&path) else {
        return;
    };
    #[cfg(feature = "wayland")]
    // SAFETY: a read-only map of a system font file, which is not rewritten in place.
    let data = match unsafe { memmap2::Mmap::map(&file) } {
        Ok(map) => FontFileData::new(map),
        Err(_) => return,
    };
    #[cfg(not(feature = "wayland"))]
    let data = {
        use std::io::Read;
        let mut bytes = Vec::new();
        if (&file).read_to_end(&mut bytes).is_err() {
            return;
        }
        FontFileData::new(bytes)
    };
    let name = "KYF31 device font".to_string();
    let mut p = player.lock().unwrap();
    // Phone fonts are bitmap fonts whose lines are exactly the font size; content made
    // for them sizes its text fields to that, and Noto's taller lines were clipped.
    p.register_device_font(FontDefinition::PhoneFontFile {
        name: name.clone(),
        is_bold: false,
        is_italic: false,
        data,
        index,
    });
    for font in [
        DefaultFont::Sans,
        DefaultFont::Serif,
        DefaultFont::Typewriter,
        DefaultFont::JapaneseGothic,
        DefaultFont::JapaneseGothicMono,
        DefaultFont::JapaneseMincho,
    ] {
        p.set_default_font(font, vec![name.clone()]);
    }
}

/// Remembered render levels for `--resolution auto`, one line per SWF:
/// "<size>:<path> <level>" in $XDG_CACHE_HOME/flashlite-player/levels.
/// Put the user's quality back if the content changed it (`_quality`, SetQuality).
pub(crate) fn keep_quality(
    player: &mut ruffle_core::Player,
    locked: Option<ruffle_render::quality::StageQuality>,
) {
    if let Some(q) = locked {
        if player.quality() != q {
            player.set_quality(q);
        }
    }
}

mod prefs {
    use ruffle_render::quality::StageQuality;
    use std::path::PathBuf;

    /// The shell config the settings app edits: the user's copy if there is one.
    fn shell_ini() -> PathBuf {
        let user = std::env::var_os("XDG_CONFIG_HOME")
            .map(PathBuf::from)
            .or_else(|| std::env::var_os("HOME").map(|h| PathBuf::from(h).join(".config")))
            .map(|d| d.join("bananui").join("shell.ini"));
        match user {
            Some(p) if p.exists() => p,
            _ => PathBuf::from("/etc/bananui/shell.ini"),
        }
    }

    /// `[group] key=` from an ini text; the last one wins, as in GKeyFile.
    pub fn value(text: &str, group: &str, key: &str) -> Option<String> {
        let mut inside = false;
        let mut found = None;
        for line in text.lines() {
            let line = line.trim();
            if line.starts_with('[') {
                inside = line == format!("[{group}]");
            } else if inside {
                if let Some((k, v)) = line.split_once('=') {
                    if k.trim() == key {
                        found = Some(v.trim().to_string());
                    }
                }
            }
        }
        found
    }

    /// `[flash] quality=low|medium|high`; anything else (auto, missing) lets the content
    /// decide, starting at high.
    pub fn app_quality() -> Option<StageQuality> {
        let text = std::fs::read_to_string(shell_ini()).ok()?;
        match value(&text, "flash", "quality")?.as_str() {
            "low" => Some(StageQuality::Low),
            "medium" => Some(StageQuality::Medium),
            "high" => Some(StageQuality::High),
            _ => None,
        }
    }

    #[cfg(test)]
    mod tests {
        #[test]
        fn reads_the_flash_group() {
            let ini = "[home]\nquality=low\n[flash]\n quality = medium \n[x]\nquality=high\n";
            assert_eq!(
                super::value(ini, "flash", "quality").as_deref(),
                Some("medium")
            );
            assert_eq!(super::value(ini, "flash", "other"), None);
            assert_eq!(super::value("quality=low", "flash", "quality"), None);
        }
    }
}

pub(crate) mod level_store {
    use std::path::{Path, PathBuf};

    fn file(name: &str) -> Option<PathBuf> {
        let base = std::env::var_os("XDG_CACHE_HOME")
            .map(PathBuf::from)
            .or_else(|| std::env::var_os("HOME").map(|h| PathBuf::from(h).join(".cache")))?;
        Some(base.join("flashlite-player").join(name))
    }

    pub fn key(path: &Path) -> String {
        let full = std::fs::canonicalize(path).unwrap_or_else(|_| path.to_path_buf());
        let size = std::fs::metadata(path).map(|m| m.len()).unwrap_or(0);
        format!("{size}:{}", full.display()).replace(['\n', ' '], "_")
    }

    pub fn load(key: &str) -> Option<f64> {
        load_value("levels", key)
            .and_then(|v| v.parse::<f64>().ok())
            .filter(|v| (0.05..=1.0).contains(v))
    }

    pub fn save(key: &str, level: f64) {
        save_value("levels", key, &format!("{level:.3}"));
    }

    /// The quality chosen with the quality key for this SWF.
    pub fn load_quality(key: &str) -> Option<ruffle_render::quality::StageQuality> {
        load_value("quality", key)?.parse().ok()
    }

    pub fn save_quality(key: &str, quality: ruffle_render::quality::StageQuality) {
        save_value("quality", key, &quality.to_string().to_ascii_lowercase());
    }

    fn load_value(name: &str, key: &str) -> Option<String> {
        let text = std::fs::read_to_string(file(name)?).ok()?;
        text.lines()
            .filter_map(|l| l.rsplit_once(' '))
            .find(|(k, _)| *k == key)
            .map(|(_, v)| v.to_string())
    }

    fn save_value(name: &str, key: &str, value: &str) {
        let Some(path) = file(name) else { return };
        let old = std::fs::read_to_string(&path).unwrap_or_default();
        let mut lines: Vec<String> = old
            .lines()
            .filter(|l| l.rsplit_once(' ').is_some_and(|(k, _)| k != key))
            .map(str::to_string)
            .collect();
        // Keep the file small: the newest 200 SWFs.
        if lines.len() >= 200 {
            lines.drain(..lines.len() - 199);
        }
        lines.push(format!("{key} {value}"));
        if let Some(dir) = path.parent() {
            let _ = std::fs::create_dir_all(dir);
        }
        let tmp = path.with_extension("tmp");
        if std::fs::write(&tmp, lines.join("\n") + "\n").is_ok() {
            let _ = std::fs::rename(&tmp, &path);
        }
    }
}
