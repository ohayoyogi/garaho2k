use anyhow::{Context, Result, bail};
use flashlite_player::{
    input::{Key, RightSoftKey, descriptor, from_keysym, phone_key},
    pacing::FramePacer,
    pixels::{Dirty, Rect, letterbox, letterbox_rect, letterbox_region},
    softkeys::SoftKeys,
};
use memmap2::MmapMut;
use ruffle_core::{
    Player,
    events::{LogicalKey, PlayerEvent},
};
use ruffle_render::quality::StageQuality;
use std::sync::{Arc, Mutex};
use std::{
    ffi::{CString, c_char, c_int, c_void},
    os::fd::{AsFd, AsRawFd, FromRawFd},
    time::{Duration, Instant},
};
use wayland_client::{
    Connection, Dispatch, Proxy, QueueHandle, WEnum, delegate_noop,
    protocol::{
        wl_buffer, wl_callback, wl_compositor, wl_keyboard, wl_registry, wl_seat, wl_shm,
        wl_shm_pool, wl_surface,
    },
};
use wayland_protocols::wp::{
    fractional_scale::v1::client::{wp_fractional_scale_manager_v1, wp_fractional_scale_v1},
    viewporter::client::{wp_viewport, wp_viewporter},
};
use wayland_protocols::xdg::shell::client::{xdg_surface, xdg_toplevel, xdg_wm_base};

#[link(name = "xkbcommon")]
unsafe extern "C" {
    fn xkb_context_new(flags: c_int) -> *mut c_void;
    fn xkb_context_unref(p: *mut c_void);
    fn xkb_keymap_new_from_string(
        c: *mut c_void,
        s: *const c_char,
        format: c_int,
        flags: c_int,
    ) -> *mut c_void;
    fn xkb_keymap_unref(p: *mut c_void);
    fn xkb_state_new(p: *mut c_void) -> *mut c_void;
    fn xkb_state_unref(p: *mut c_void);
    fn xkb_state_key_get_one_sym(p: *mut c_void, key: u32) -> u32;
    fn xkb_keymap_key_repeats(p: *mut c_void, key: u32) -> c_int;
    fn xkb_state_update_mask(p: *mut c_void, a: u32, b: u32, c: u32, d: u32, e: u32, f: u32)
    -> u32;
}
struct Xkb {
    context: *mut c_void,
    map: *mut c_void,
    state: *mut c_void,
}
impl Xkb {
    fn new() -> Self {
        unsafe {
            Self {
                context: xkb_context_new(0),
                map: std::ptr::null_mut(),
                state: std::ptr::null_mut(),
            }
        }
    }
    fn load(&mut self, bytes: &[u8]) {
        unsafe {
            if !self.state.is_null() {
                xkb_state_unref(self.state);
                self.state = std::ptr::null_mut();
            }
            if !self.map.is_null() {
                xkb_keymap_unref(self.map);
                self.map = std::ptr::null_mut();
            }
            if let Ok(s) = CString::new(bytes.strip_suffix(&[0]).unwrap_or(bytes)) {
                self.map = xkb_keymap_new_from_string(self.context, s.as_ptr(), 1, 0);
                if !self.map.is_null() {
                    self.state = xkb_state_new(self.map);
                }
            }
        }
    }
    fn sym(&self, key: u32) -> u32 {
        unsafe {
            if self.state.is_null() {
                0
            } else {
                xkb_state_key_get_one_sym(self.state, key + 8)
            }
        }
    }
    fn repeats(&self, key: u32) -> bool {
        unsafe { !self.map.is_null() && xkb_keymap_key_repeats(self.map, key + 8) != 0 }
    }
}
impl Drop for Xkb {
    fn drop(&mut self) {
        unsafe {
            if !self.state.is_null() {
                xkb_state_unref(self.state)
            }
            if !self.map.is_null() {
                xkb_keymap_unref(self.map)
            }
            if !self.context.is_null() {
                xkb_context_unref(self.context)
            }
        }
    }
}

struct Buffer {
    proxy: wl_buffer::WlBuffer,
    map: MmapMut,
    busy: bool,
    width: i32,
    height: i32,
    /// Stage region that changed since this buffer was last written (buffer age).
    age: Dirty,
    /// Stage size the buffer content was converted from.
    stage: (usize, usize),
}
pub struct State {
    surface: Option<wl_surface::WlSurface>,
    shm: Option<wl_shm::WlShm>,
    wm: Option<xdg_wm_base::XdgWmBase>,
    xdg: Option<xdg_surface::XdgSurface>,
    top: Option<xdg_toplevel::XdgToplevel>,
    keyboard: Option<wl_keyboard::WlKeyboard>,
    fractional: Option<wp_fractional_scale_manager_v1::WpFractionalScaleManagerV1>,
    viewporter: Option<wp_viewporter::WpViewporter>,
    /// Both set when the compositor offers fractional scaling: buffers are then drawn at
    /// the output's device pixels and shown through the viewport at the surface size.
    /// Otherwise buffers are twice the surface size at buffer_scale 2.
    viewport: Option<(
        wp_viewport::WpViewport,
        wp_fractional_scale_v1::WpFractionalScaleV1,
    )>,
    /// Preferred scale in 120ths (2x until the compositor says otherwise).
    scale120: u32,
    buffers: [Option<Buffer>; 2],
    /// Stage region changed since the last attached frame (frames dropped for lack of a
    /// free buffer); `Full` until the first present.
    unshown: Dirty,
    /// Buffer and stage size of the last attached frame.
    shown: Option<(i32, i32, usize, usize)>,
    width: i32,
    height: i32,
    configured: bool,
    running: bool,
    pacer: FramePacer,
    render_at: Instant,
    xkb: Xkb,
    player: Arc<Mutex<Player>>,
    flash_lite: bool,
    repeat: Option<(u32, Instant)>,
    rate: i32,
    delay: i32,
    right: RightSoftKey,
    soft: SoftKeys,
    /// The content's soft-key labels after SetSoftKeys; None while the player owns the
    /// soft keys (the core drops them until then).
    content_soft: Option<(String, String)>,
    /// The quality the user chose (setting, --quality or the quality key), kept even
    /// when the content changes its own.
    locked_quality: Option<StageQuality>,
    quality_key: String,
}
impl State {
    fn update_soft_labels(&mut self) {
        let q = match self
            .locked_quality
            .unwrap_or_else(|| self.player.lock().unwrap().quality())
        {
            StageQuality::Low => "画質：低",
            StageQuality::Medium => "画質：中",
            _ => "画質：高",
        };
        match &self.content_soft {
            Some((l, r)) => {
                let (l, r) = (l.clone(), r.clone());
                self.soft.set_all([&l, &r, q, ""])
            }
            None if self.flash_lite => self.soft.set_all(["", "終了", q, ""]),
            None => self.soft.set_all(["", "長押しで終了", q, ""]),
        }
    }
    /// The quality key (mail, bottom-left): low, medium, high in turn, remembered per SWF.
    fn cycle_quality(&mut self) {
        let mut p = self.player.lock().unwrap();
        let next = match self.locked_quality.unwrap_or_else(|| p.quality()) {
            StageQuality::Low => StageQuality::Medium,
            StageQuality::Medium => StageQuality::High,
            _ => StageQuality::Low,
        };
        p.set_quality(next);
        drop(p);
        self.locked_quality = Some(next);
        crate::level_store::save_quality(&self.quality_key, next);
        self.update_soft_labels();
    }
    fn init(&mut self, q: &QueueHandle<Self>) {
        if self.xdg.is_none() && self.surface.is_some() && self.wm.is_some() {
            let s = self.surface.as_ref().unwrap();
            let x = self.wm.as_ref().unwrap().get_xdg_surface(s, q, ());
            let t = x.get_toplevel(q, ());
            t.set_app_id(flashlite_player::APP_ID.into());
            t.set_title("flashlite-player".into());
            // Commit the role first: a fullscreen request before the initial commit is
            // scheduled on an uninitialized xdg_surface (phoc logs it and drops it).
            s.commit();
            t.set_fullscreen(None);
            self.xdg = Some(x);
            self.top = Some(t);
        }
    }
    /// Ask for the preferred scale once the surface and both managers exist (the
    /// globals can come in any order).
    fn init_scale(&mut self, q: &QueueHandle<Self>) {
        if self.viewport.is_some() {
            return;
        }
        let (Some(s), Some(f), Some(v)) = (&self.surface, &self.fractional, &self.viewporter)
        else {
            return;
        };
        self.viewport = Some((v.get_viewport(s, q, ()), f.get_fractional_scale(s, q, ())));
        eprintln!("Wayland: fractional scaling available (wp_fractional_scale_v1 + wp_viewporter)");
    }
    /// Size in pixels of the buffers shown for the current surface size and scale. The
    /// renderer draws at this size when it follows the window (native resolution).
    pub fn buffer_size(&self) -> (u32, u32) {
        let (w, h) = if self.viewport.is_some() {
            // Rounded halfway away from zero, like the compositor (fractional-scale-v1).
            let f = |v: i32| ((v.max(0) as u64 * self.scale120 as u64 + 60) / 120) as i32;
            (f(self.width), f(self.height))
        } else {
            (self.width.saturating_mul(2), self.height.saturating_mul(2))
        };
        (w.max(1) as u32, h.max(1) as u32)
    }
    /// Whether a frame of `sw` x `sh` must be shown even if the stage did not change: the
    /// surface was resized or rescaled since the last attached frame, or nothing was
    /// attached yet, or a changed frame was dropped.
    pub fn needs_present(&self, sw: usize, sh: usize) -> bool {
        let (w, h) = self.buffer_size();
        !self.unshown.is_clean() || self.shown != Some((w as i32, h as i32, sw, sh))
    }
    fn key(&mut self, sym: u32, down: bool) {
        let trace = std::env::var_os("FLASHLITE_TRACE").is_some();
        let Some(key) = from_keysym(sym) else {
            if trace {
                eprintln!(
                    "key sym {sym:#x} {} unmapped",
                    if down { "down" } else { "up" }
                );
            }
            return;
        };
        if key == Key::End {
            if down {
                self.running = false;
            }
            return;
        }
        if key == Key::Function(3) {
            if down {
                self.cycle_quality();
            }
            return;
        }
        if self.flash_lite {
            // The core maps handset keys to what Flash Lite content sees (keyPress, Key codes,
            // ExtendedKey, D-pad focus) and drops soft keys until SetSoftKeys.
            if let Some(k) = phone_key(&key) {
                let handled = self.player.lock().unwrap().handle_phone_key(k, down);
                if trace {
                    eprintln!(
                        "key {k:?} {} handled={handled}",
                        if down { "down" } else { "up" }
                    );
                }
            }
            return;
        }
        let Some(descriptor) = descriptor(sym) else {
            return;
        };
        let logical = descriptor.logical_key;
        let mut p = self.player.lock().unwrap();
        p.handle_event(if down {
            PlayerEvent::KeyDown { key: descriptor }
        } else {
            PlayerEvent::KeyUp { key: descriptor }
        });
        if down {
            if let LogicalKey::Character(c) = logical {
                p.handle_event(PlayerEvent::TextInput { codepoint: c });
            }
        }
    }
    fn allocate(&mut self, i: usize, q: &QueueHandle<Self>) -> Result<()> {
        let (w, h) = self.buffer_size();
        let (w, h) = (w as i32, h as i32);
        anyhow::ensure!(
            w > 0 && h > 0 && w <= 8192 && h <= 8192,
            "invalid surface size"
        );
        let size = w as usize * h as usize * 4;
        let name = CString::new("flashlite-shm")?;
        let fd = unsafe { libc::memfd_create(name.as_ptr(), libc::MFD_CLOEXEC) };
        if fd < 0 {
            return Err(std::io::Error::last_os_error().into());
        }
        let file = unsafe { std::fs::File::from_raw_fd(fd) };
        file.set_len(size as u64)?;
        let map = unsafe { MmapMut::map_mut(&file)? };
        let pool = self
            .shm
            .as_ref()
            .unwrap()
            .create_pool(file.as_fd(), size as i32, q, ());
        let proxy = pool.create_buffer(0, w, h, w * 4, wl_shm::Format::Xrgb8888, q, i);
        pool.destroy();
        self.buffers[i] = Some(Buffer {
            proxy,
            map,
            busy: false,
            width: w,
            height: h,
            age: Dirty::Full,
            stage: (0, 0),
        });
        Ok(())
    }
    /// The content did not change: the compositor keeps showing the last buffer.
    pub fn skip(&mut self) {
        self.pacer.skipped(self.render_at);
    }
    /// Show a stage frame of `sw` x `sh` premultiplied RGBA pixels (rows `stride` bytes).
    ///
    /// `damage` lists the stage rectangles (x0, y0, x1, y1, exclusive ends) that changed
    /// since the previous call; `None` means the whole frame. Only the output pixels
    /// sampling the changed region (plus whatever the chosen buffer missed since it was
    /// last written) are converted, and only the changed region is damaged.
    ///
    /// An empty list (or only empty rectangles) means nothing changed: like `skip`, nothing
    /// is attached, the frame callback is kept and `Ok(false)` is returned, unless an
    /// earlier changed frame was dropped for lack of a free buffer or the surface was
    /// resized, in which case the frame is shown now.
    /// `Ok(false)` is also returned when every buffer is still held by the compositor; the
    /// damage is then remembered for the next present.
    pub fn present(
        &mut self,
        q: &QueueHandle<Self>,
        pixels: &[u8],
        stride: usize,
        sw: usize,
        sh: usize,
        damage: Option<&[Rect]>,
    ) -> Result<bool> {
        let frame = Dirty::from_damage(damage);
        let (bw, bh) = self.buffer_size();
        let (bw, bh) = (bw as i32, bh as i32);
        // A configure resize still needs a new frame even when the stage did not change.
        let resized = self.shown != Some((bw, bh, sw, sh));
        if frame.is_clean() && self.unshown.is_clean() && !resized {
            self.skip();
            return Ok(false);
        }
        let Some(i) = self
            .buffers
            .iter()
            .position(|b| b.as_ref().is_none_or(|b| !b.busy))
        else {
            // Dropped: no buffer holds this frame, so all of them and the screen miss it.
            for b in self.buffers.iter_mut().flatten() {
                b.age.add(frame);
            }
            self.unshown.add(frame);
            return Ok(false);
        };
        if self.buffers[i]
            .as_ref()
            .is_none_or(|b| b.width != bw || b.height != bh)
        {
            if let Some(b) = self.buffers[i].take() {
                b.proxy.destroy();
            }
            self.allocate(i, q)?;
        }
        for (j, b) in self.buffers.iter_mut().enumerate() {
            if let Some(b) = b
                && j != i
            {
                b.age.add(frame);
            }
        }
        let b = self.buffers[i].as_mut().unwrap();
        let (dw, dh) = (b.width as usize, b.height as usize);
        let mut write = b.age;
        write.add(frame);
        if b.stage != (sw, sh) {
            write = Dirty::Full;
        }
        match write {
            Dirty::Full => letterbox(pixels, sw, sh, stride, &mut b.map, dw, dh),
            Dirty::Rect(r) => {
                letterbox_region(pixels, sw, sh, stride, &mut b.map, dw, dh, r);
            }
            Dirty::Clean => {}
        }
        b.age = Dirty::Clean;
        b.stage = (sw, sh);
        let mut changed = self.unshown;
        changed.add(frame);
        if self.shown != Some((b.width, b.height, sw, sh)) {
            changed = Dirty::Full;
        }
        let surface = self.surface.as_ref().unwrap();
        // Surface units per 120 buffer pixels, for damage on old surfaces.
        let unit = if let Some((viewport, _)) = &self.viewport {
            surface.set_buffer_scale(1);
            viewport.set_destination(self.width, self.height);
            self.scale120
        } else {
            surface.set_buffer_scale(2);
            240
        };
        surface.attach(Some(&b.proxy), 0, 0);
        match changed {
            Dirty::Rect(r) => {
                let (x0, y0, x1, y1) = letterbox_rect(sw, sh, dw, dh, r);
                if x0 < x1 && y0 < y1 {
                    let (x0, y0, x1, y1) = (x0 as i32, y0 as i32, x1 as i32, y1 as i32);
                    if surface.version() >= 4 {
                        surface.damage_buffer(x0, y0, x1 - x0, y1 - y0);
                    } else {
                        // Surface coordinates, rounded outward.
                        let u = unit as i64;
                        let to = |v: i32| v as i64 * 120;
                        let (sx0, sy0) = ((to(x0) / u) as i32, (to(y0) / u) as i32);
                        let (sx1, sy1) = ((to(x1) + u - 1) / u, (to(y1) + u - 1) / u);
                        let (sx1, sy1) = (sx1 as i32, sy1 as i32);
                        surface.damage(sx0, sy0, sx1 - sx0, sy1 - sy0);
                    }
                }
            }
            _ => surface.damage(0, 0, self.width, self.height),
        }
        surface.frame(q, ());
        surface.commit();
        b.busy = true;
        self.shown = Some((b.width, b.height, sw, sh));
        self.unshown = Dirty::Clean;
        self.pacer.presented(self.render_at);
        Ok(true)
    }
}
impl Dispatch<wl_registry::WlRegistry, ()> for State {
    fn event(
        s: &mut Self,
        r: &wl_registry::WlRegistry,
        e: wl_registry::Event,
        _: &(),
        _: &Connection,
        q: &QueueHandle<Self>,
    ) {
        if let wl_registry::Event::Global {
            name,
            interface,
            version,
        } = e
        {
            match interface.as_str() {
                "wl_compositor" => {
                    let c =
                        r.bind::<wl_compositor::WlCompositor, _, _>(name, version.min(4), q, ());
                    s.surface = Some(c.create_surface(q, ()));
                    s.init(q);
                    s.init_scale(q);
                }
                "wp_fractional_scale_manager_v1"
                    if std::env::var_os("FLASHLITE_NO_FRACTIONAL").is_none() =>
                {
                    s.fractional = Some(r.bind(name, 1, q, ()));
                    s.init_scale(q);
                }
                "wp_viewporter" => {
                    s.viewporter = Some(r.bind(name, 1, q, ()));
                    s.init_scale(q);
                }
                "wl_shm" => s.shm = Some(r.bind(name, 1, q, ())),
                "xdg_wm_base" => {
                    s.wm = Some(r.bind(name, version.min(6), q, ()));
                    s.init(q);
                }
                "wl_seat" => {
                    r.bind::<wl_seat::WlSeat, _, _>(name, version.min(7), q, ());
                }
                _ => (),
            }
        }
    }
}
delegate_noop!(State: ignore wl_compositor::WlCompositor);
delegate_noop!(State: ignore wl_surface::WlSurface);
delegate_noop!(State: ignore wl_shm::WlShm);
delegate_noop!(State: ignore wl_shm_pool::WlShmPool);
delegate_noop!(State: ignore wp_fractional_scale_manager_v1::WpFractionalScaleManagerV1);
delegate_noop!(State: ignore wp_viewporter::WpViewporter);
delegate_noop!(State: ignore wp_viewport::WpViewport);
impl Dispatch<wp_fractional_scale_v1::WpFractionalScaleV1, ()> for State {
    fn event(
        s: &mut Self,
        _: &wp_fractional_scale_v1::WpFractionalScaleV1,
        e: wp_fractional_scale_v1::Event,
        _: &(),
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        if let wp_fractional_scale_v1::Event::PreferredScale { scale } = e
            && scale > 0
            && scale != s.scale120
        {
            s.scale120 = scale;
            let (w, h) = s.buffer_size();
            eprintln!(
                "Wayland: preferred scale {:.3} ({scale}/120), buffer {w}x{h} for surface {}x{}",
                scale as f64 / 120.0,
                s.width,
                s.height
            );
        }
    }
}
impl Dispatch<wl_buffer::WlBuffer, usize> for State {
    fn event(
        s: &mut Self,
        _: &wl_buffer::WlBuffer,
        e: wl_buffer::Event,
        i: &usize,
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        if let wl_buffer::Event::Release = e {
            if let Some(b) = s.buffers[*i].as_mut() {
                b.busy = false;
            }
        }
    }
}
impl Dispatch<wl_callback::WlCallback, ()> for State {
    fn event(
        s: &mut Self,
        _: &wl_callback::WlCallback,
        _: wl_callback::Event,
        _: &(),
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        s.pacer.callback();
    }
}
impl Dispatch<xdg_wm_base::XdgWmBase, ()> for State {
    fn event(
        _: &mut Self,
        w: &xdg_wm_base::XdgWmBase,
        e: xdg_wm_base::Event,
        _: &(),
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        if let xdg_wm_base::Event::Ping { serial } = e {
            w.pong(serial)
        }
    }
}
impl Dispatch<xdg_surface::XdgSurface, ()> for State {
    fn event(
        s: &mut Self,
        x: &xdg_surface::XdgSurface,
        e: xdg_surface::Event,
        _: &(),
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        if let xdg_surface::Event::Configure { serial } = e {
            x.ack_configure(serial);
            if !s.configured {
                s.pacer.callback();
            }
            s.configured = true;
        }
    }
}
impl Dispatch<xdg_toplevel::XdgToplevel, ()> for State {
    fn event(
        s: &mut Self,
        _: &xdg_toplevel::XdgToplevel,
        e: xdg_toplevel::Event,
        _: &(),
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        match e {
            xdg_toplevel::Event::Close => s.running = false,
            xdg_toplevel::Event::Configure {
                width,
                height,
                states,
            } => {
                if width > 0 && height > 0 {
                    s.width = width;
                    s.height = height;
                }
                let suspended = states
                    .chunks_exact(4)
                    .any(|v| u32::from_ne_bytes(v.try_into().unwrap()) == 9);
                s.pacer.set_suspended(suspended, Instant::now());
            }
            _ => (),
        }
    }
}
impl Dispatch<wl_seat::WlSeat, ()> for State {
    fn event(
        s: &mut Self,
        seat: &wl_seat::WlSeat,
        e: wl_seat::Event,
        _: &(),
        _: &Connection,
        q: &QueueHandle<Self>,
    ) {
        if let wl_seat::Event::Capabilities {
            capabilities: WEnum::Value(c),
        } = e
        {
            if c.contains(wl_seat::Capability::Keyboard) {
                if s.keyboard.is_none() {
                    s.keyboard = Some(seat.get_keyboard(q, ()));
                }
            } else if let Some(k) = s.keyboard.take() {
                k.release();
                s.repeat = None;
                s.right.cancel();
            }
        }
    }
}
impl Dispatch<wl_keyboard::WlKeyboard, ()> for State {
    fn event(
        s: &mut Self,
        _: &wl_keyboard::WlKeyboard,
        e: wl_keyboard::Event,
        _: &(),
        _: &Connection,
        _: &QueueHandle<Self>,
    ) {
        match e {
            wl_keyboard::Event::Keymap {
                format: WEnum::Value(wl_keyboard::KeymapFormat::XkbV1),
                fd,
                size,
            } => {
                // The compositor may share one open file (and so its offset) among all
                // clients; map it from offset 0, privately, as wl_keyboard requires.
                let file = std::fs::File::from(fd);
                match unsafe {
                    memmap2::MmapOptions::new()
                        .len(size as usize)
                        .map_copy_read_only(&file)
                } {
                    Ok(map) => s.xkb.load(&map),
                    Err(e) => eprintln!("キーマップを読めません: {e}"),
                }
            }
            wl_keyboard::Event::Modifiers {
                mods_depressed,
                mods_latched,
                mods_locked,
                group,
                ..
            } => unsafe {
                if !s.xkb.state.is_null() {
                    xkb_state_update_mask(
                        s.xkb.state,
                        mods_depressed,
                        mods_latched,
                        mods_locked,
                        0,
                        0,
                        group,
                    );
                }
            },
            wl_keyboard::Event::Enter { .. } => {
                if std::env::var_os("FLASHLITE_TRACE").is_some() {
                    eprintln!("keyboard enter");
                }
                s.soft.set_foreground(true);
                s.player
                    .lock()
                    .unwrap()
                    .handle_event(PlayerEvent::FocusGained);
            }
            wl_keyboard::Event::Leave { .. } => {
                if std::env::var_os("FLASHLITE_TRACE").is_some() {
                    eprintln!("keyboard leave");
                }
                s.soft.set_foreground(false);
                s.repeat = None;
                s.right.cancel();
                s.player
                    .lock()
                    .unwrap()
                    .handle_event(PlayerEvent::FocusLost);
            }
            wl_keyboard::Event::RepeatInfo { rate, delay } => {
                s.rate = rate;
                s.delay = delay;
                if rate <= 0 {
                    s.repeat = None;
                }
            }
            wl_keyboard::Event::Key {
                key,
                state: WEnum::Value(v),
                ..
            } => {
                let down = v == wl_keyboard::KeyState::Pressed;
                let sym = s.xkb.sym(key);
                s.key(sym, down);
                if from_keysym(sym) == Some(Key::PageDown) {
                    // The content's right soft key: hold it to quit. Before SetSoftKeys it
                    // is the player's "終了" and quits at once.
                    if s.flash_lite && s.content_soft.is_none() {
                        if !down {
                            s.running = false;
                        }
                    } else if down {
                        s.right.press(Instant::now());
                    } else if s.right.release(Instant::now()) {
                        s.running = false;
                    }
                }
                if down && s.rate > 0 && s.xkb.repeats(key) {
                    s.repeat = Some((
                        key,
                        Instant::now() + Duration::from_millis(s.delay.max(0) as u64),
                    ));
                } else if !down && s.repeat.is_some_and(|(k, _)| k == key) {
                    s.repeat = None;
                }
            }
            _ => (),
        }
    }
}

pub fn run(
    player: Arc<Mutex<Player>>,
    fps: f64,
    mut render: impl FnMut(&mut State, &QueueHandle<State>) -> Result<bool>,
    stats: bool,
    requests: flashlite_player::flashlite::SharedRequests,
    flash_lite: bool,
    locked_quality: Option<StageQuality>,
    quality_key: String,
) -> Result<()> {
    let conn = Connection::connect_to_env().context("Wayland 接続に失敗")?;
    let mut queue = conn.new_event_queue();
    let q = queue.handle();
    conn.display().get_registry(&q, ());
    let now = Instant::now();
    let mut s = State {
        surface: None,
        shm: None,
        wm: None,
        xdg: None,
        top: None,
        keyboard: None,
        fractional: None,
        viewporter: None,
        viewport: None,
        scale120: 240,
        buffers: [None, None],
        unshown: Dirty::Full,
        shown: None,
        width: 240,
        height: 427,
        configured: false,
        running: true,
        pacer: FramePacer::new(fps, now),
        render_at: now,
        xkb: Xkb::new(),
        player,
        flash_lite,
        repeat: None,
        rate: 25,
        delay: 600,
        right: RightSoftKey::default(),
        soft: SoftKeys::default(),
        content_soft: None,
        locked_quality,
        quality_key,
    };
    s.update_soft_labels();
    queue.roundtrip(&mut s)?;
    if s.surface.is_none() || s.shm.is_none() || s.wm.is_none() {
        bail!("Wayland globals missing")
    };
    let mut count = 0u64;
    let mut sum = Duration::ZERO;
    let mut max = Duration::ZERO;
    let mut last = Instant::now();
    while s.running {
        queue.dispatch_pending(&mut s)?;
        {
            // FSCommand2 requests from the content (made while the player ran a frame).
            let mut r = requests.lock().unwrap();
            if let Some(labels) = r.soft_keys.take() {
                s.content_soft = labels;
                s.update_soft_labels();
            }
            // The user's quality wins over the content's (SetQuality here, _quality in
            // ActionScript).
            match (r.quality.take(), s.locked_quality) {
                (_, Some(_)) => {
                    crate::keep_quality(&mut s.player.lock().unwrap(), s.locked_quality)
                }
                (Some(q), None) => {
                    s.player.lock().unwrap().set_quality(q);
                    s.update_soft_labels();
                }
                (None, None) => {}
            }
            // Always full screen already; nothing to do for FullScreen.
            r.fullscreen = None;
            if r.quit {
                break;
            }
        }
        let now = Instant::now();
        s.soft.dispatch(now);
        if s.right.deadline().is_some_and(|t| now >= t) {
            break;
        }
        if let Some((key, at)) = s.repeat {
            if now >= at {
                let sym = s.xkb.sym(key);
                s.key(sym, true);
                s.repeat = Some((
                    key,
                    now + Duration::from_secs_f64(1.0 / s.rate.clamp(1, 1000) as f64),
                ));
            }
        }
        if s.configured
            && s.pacer.wait(now) == Some(Duration::ZERO)
            && s.buffers.iter().any(|b| b.as_ref().is_none_or(|b| !b.busy))
        {
            let start = Instant::now();
            s.render_at = start;
            if render(&mut s, &q)? {
                let elapsed = start.elapsed();
                count += 1;
                sum += elapsed;
                max = max.max(elapsed);
            }
        }
        if stats && last.elapsed() >= Duration::from_secs(10) {
            eprintln!(
                "fps {:.1}, frame mean {:.2} ms, max {:.2} ms, {}",
                count as f64 / last.elapsed().as_secs_f64(),
                sum.as_secs_f64() * 1000.0 / count.max(1) as f64,
                max.as_secs_f64() * 1000.0,
                super::rss()
            );
            count = 0;
            sum = Duration::ZERO;
            max = Duration::ZERO;
            last = Instant::now();
        }
        let mut timeout = if s.buffers.iter().any(|b| b.as_ref().is_none_or(|b| !b.busy)) {
            s.pacer.wait(Instant::now())
        } else {
            None
        };
        for t in [
            s.repeat.map(|x| x.1),
            s.right.deadline(),
            s.soft.retry_deadline(),
        ]
        .into_iter()
        .flatten()
        {
            let d = t.saturating_duration_since(Instant::now());
            timeout = Some(timeout.map_or(d, |x| x.min(d)));
        }
        if stats {
            let d = (last + Duration::from_secs(10)).saturating_duration_since(Instant::now());
            timeout = Some(timeout.map_or(d, |x| x.min(d)));
        }
        if let Some(guard) = queue.prepare_read() {
            let want_write = match conn.flush() {
                Ok(()) => false,
                Err(wayland_client::backend::WaylandError::Io(e))
                    if e.kind() == std::io::ErrorKind::WouldBlock =>
                {
                    true
                }
                Err(e) => return Err(e.into()),
            };
            let mut pfds = [
                libc::pollfd {
                    fd: conn.as_fd().as_raw_fd(),
                    events: libc::POLLIN | if want_write { libc::POLLOUT } else { 0 },
                    revents: 0,
                },
                libc::pollfd {
                    fd: -1,
                    events: 0,
                    revents: 0,
                },
            ];
            if let Some((fd, write)) = s.soft.poll_interest() {
                pfds[1].fd = fd;
                pfds[1].events = libc::POLLIN | if write { libc::POLLOUT } else { 0 };
            }
            let ms = timeout.map_or(-1, |d| {
                d.as_millis()
                    .saturating_add(u128::from(d.subsec_nanos() % 1_000_000 != 0))
                    .min(i32::MAX as u128) as i32
            });
            let n = unsafe { libc::poll(pfds.as_mut_ptr(), 2, ms) };
            if n < 0 {
                drop(guard);
                if std::io::Error::last_os_error().kind() != std::io::ErrorKind::Interrupted {
                    return Err(std::io::Error::last_os_error().into());
                }
            } else if pfds[0].revents & libc::POLLIN != 0 {
                guard.read()?;
            } else {
                drop(guard);
                if pfds[0].revents & (libc::POLLERR | libc::POLLHUP | libc::POLLNVAL) != 0 {
                    bail!("Wayland disconnected")
                }
            }
        }
    }
    Ok(())
}
