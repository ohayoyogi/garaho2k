// SPDX-License-Identifier: MIT OR Apache-2.0
//! Ruffle's PCM/ADPCM/MP3 mixer with an ALSA stream owned by the player loop.
use crate::audio_suppression::{AudioSuppression, Suppression};
use anyhow::{Context, Result, bail};
use cpal::traits::{DeviceTrait, HostTrait, StreamTrait};
use cpal::{BufferSize, SampleFormat, SampleRate, StreamConfig};
use ruffle_core::backend::audio::{
    AudioBackend, AudioMixer, AudioMixerProxy, DecodeError, RegisterError, SoundHandle,
    SoundInstanceHandle, SoundStreamInfo, SoundTransform, Substream, swf,
};
use ruffle_core::{FloatDuration, tag_utils::SwfSlice};
use std::any::Any;
use std::time::{Duration, Instant};

const PREFERRED_RATE: SampleRate = SampleRate(48_000);
const IDLE_GRACE: Duration = Duration::from_millis(1_500);
const RETRY_DELAY: Duration = Duration::from_secs(1);
const FORMATS: [SampleFormat; 8] = [
    SampleFormat::I16,
    SampleFormat::F32,
    SampleFormat::I32,
    SampleFormat::F64,
    SampleFormat::U16,
    SampleFormat::U32,
    SampleFormat::I8,
    SampleFormat::U8,
];

#[derive(Debug, PartialEq, Eq)]
enum PcmAction {
    Keep,
    Open,
    CloseIdle,
    Suppress,
}

#[derive(Default)]
struct PcmLifetime {
    idle_since: Option<Instant>,
}

impl PcmLifetime {
    fn update(
        &mut self,
        now: Instant,
        open: bool,
        active: bool,
        suppression: Suppression,
    ) -> PcmAction {
        if suppression == Suppression::Active {
            self.idle_since = None;
            return PcmAction::Suppress;
        }
        if active || !open {
            self.idle_since = None;
        }
        if !open && active && suppression == Suppression::Clear {
            return PcmAction::Open;
        }
        if open && !active {
            let since = *self.idle_since.get_or_insert(now);
            if now.duration_since(since) >= IDLE_GRACE {
                return PcmAction::CloseIdle;
            }
        }
        PcmAction::Keep
    }
}

pub struct AlsaAudio {
    device: String,
    pace_headless: bool,
    suppression: AudioSuppression,
    was_suppressed: bool,
    generation: usize,
    mixer: AudioMixer,
    stream: Option<cpal::Stream>,
    lifetime: PcmLifetime,
    retry_at: Option<Instant>,
    playing: bool,
}

impl AlsaAudio {
    /// The ALSA PCM is resolved on first playback, after sound registration.
    pub fn new(device: &str, pace_headless: bool, suppression: AudioSuppression) -> Self {
        Self {
            device: device.to_owned(),
            pace_headless,
            suppression,
            was_suppressed: false,
            generation: 0,
            mixer: AudioMixer::new(2, PREFERRED_RATE.0),
            stream: None,
            lifetime: PcmLifetime::default(),
            retry_at: None,
            playing: true,
        }
    }

    fn open_output(&mut self) -> Result<(cpal::Stream, StreamConfig, SampleFormat)> {
        let host = cpal::default_host();
        let dev = if self.device == "default" {
            host.default_output_device()
        } else {
            host.output_devices()?
                .find(|d| d.name().ok().as_deref() == Some(&self.device))
        }
        .with_context(|| format!("ALSA の出力先が見つかりません: {}", self.device))?;

        let preferred = StreamConfig {
            channels: 2,
            sample_rate: PREFERRED_RATE,
            buffer_size: BufferSize::Default,
        };
        let mut preferred_error = None;
        if let Ok(supported) = dev.supported_output_configs() {
            let supported: Vec<_> = supported.collect();
            for format in FORMATS {
                if supported.iter().any(|c| {
                    c.channels() == preferred.channels
                        && c.sample_format() == format
                        && (c.min_sample_rate()..=c.max_sample_rate()).contains(&PREFERRED_RATE)
                }) {
                    match self.build_stream(&dev, &preferred, format) {
                        Ok(stream) => return Ok((stream, preferred, format)),
                        Err(error) => preferred_error = Some(error),
                    }
                }
            }
        }

        let fallback = (|| -> Result<_> {
            let supported = dev.default_output_config()?;
            let format = supported.sample_format();
            let config = supported.config();
            let stream = self.build_stream(&dev, &config, format)?;
            Ok((stream, config, format))
        })();
        fallback.with_context(|| match preferred_error {
            Some(error) => format!("ALSA 48000 Hz・2 ch を開けません: {error:#}"),
            None => "ALSA 48000 Hz・2 ch を選べません".into(),
        })
    }

    fn build_stream(
        &mut self,
        device: &cpal::Device,
        config: &StreamConfig,
        format: SampleFormat,
    ) -> Result<cpal::Stream> {
        if !FORMATS.contains(&format) || config.channels == 0 {
            bail!("未対応の設定: {format:?}, {} ch", config.channels);
        }
        let channels = usize::from(config.channels);
        let mixed_channels = channels.min(2);
        self.mixer
            .set_output_format(mixed_channels as u8, config.sample_rate.0);
        let proxy = self.mixer.proxy();
        let suppression = self.suppression.clone();
        let generation = self.generation;
        // A file PCM backed by null accepts buffers immediately. Each newly
        // opened stream needs its own real-time buffer clock.
        let mut next_buffer = Instant::now();
        let samples_per_second = f64::from(config.sample_rate.0) * f64::from(config.channels);
        let pace_headless = self.pace_headless;
        let mut scratch = Vec::new();
        let stream = device.build_output_stream_raw(
            config,
            format,
            move |data, _| {
                if pace_headless {
                    std::thread::sleep(next_buffer.saturating_duration_since(Instant::now()));
                    let interval = Duration::from_secs_f64(data.len() as f64 / samples_per_second);
                    next_buffer = (next_buffer + interval).max(Instant::now());
                }
                let snapshot = suppression.snapshot();
                let audible = snapshot.state == Suppression::Clear && snapshot.generation == generation;
                macro_rules! write {
                    ($sample:ty, $mix:expr) => {
                        write_buffer(
                            data.as_slice_mut::<$sample>().expect("cpal stream format"),
                            channels,
                            audible,
                            $mix,
                        )
                    };
                }
                match format {
                    SampleFormat::I8 => write!(i8, |b| proxy.mix(b)),
                    SampleFormat::I16 => write!(i16, |b| proxy.mix(b)),
                    SampleFormat::I32 => write!(i32, |b| proxy.mix(b)),
                    SampleFormat::F32 => write!(f32, |b| proxy.mix(b)),
                    SampleFormat::F64 => write!(f64, |b| proxy.mix(b)),
                    SampleFormat::U8 => write!(u8, |b| mix_unsigned(&proxy, b, &mut scratch)),
                    SampleFormat::U16 => write!(u16, |b| mix_unsigned(&proxy, b, &mut scratch)),
                    SampleFormat::U32 => write!(u32, |b| mix_unsigned(&proxy, b, &mut scratch)),
                    _ => unreachable!("format checked before opening"),
                }
            },
            |err| eprintln!("音声出力のエラー: {err}"),
            None,
        )?;
        stream.play()?;
        Ok(stream)
    }

    fn close_output(&mut self, reason: &str) {
        if let Some(stream) = self.stream.take() {
            drop(stream);
            eprintln!("音声: ALSA PCM を閉じました（{reason}）");
        }
    }

    fn can_start_effect(&mut self, now: Instant) -> bool {
        // A key handler may request a new sound before the next poll.
        self.playing
            && self.apply_suppression() != Suppression::Active
            && self.retry_at.is_none_or(|retry_at| now >= retry_at)
    }

    fn apply_suppression(&mut self) -> Suppression {
        let snapshot = self.suppression.snapshot();
        let active = snapshot.state == Suppression::Active;
        if snapshot.generation != self.generation || (active && !self.was_suppressed) {
            self.generation = snapshot.generation;
            self.was_suppressed = true;
            eprintln!("音声: 抑止");
            self.mixer.stop_all_sounds();
            self.close_output("抑止");
            self.lifetime.idle_since = None;
        }
        if !active && self.was_suppressed {
            self.was_suppressed = false;
            eprintln!("音声: 抑止解除");
        }
        snapshot.state
    }

    fn update_output(&mut self, now: Instant) {
        let suppression = self.apply_suppression();
        match self.lifetime.update(
            now,
            self.stream.is_some(),
            self.mixer.has_active_sounds(),
            suppression,
        ) {
            PcmAction::Keep | PcmAction::Suppress => {}
            PcmAction::CloseIdle => self.close_output("無音 1500 ms"),
            PcmAction::Open => {
                let began = Instant::now();
                match self.open_output() {
                    Ok((stream, config, format)) => {
                        let elapsed = began.elapsed().as_secs_f64() * 1000.0;
                        let buffer = match config.buffer_size {
                            BufferSize::Default => "自動（cpal は実サイズを公開しません）".into(),
                            BufferSize::Fixed(frames) => format!("{frames} フレーム"),
                        };
                        eprintln!(
                            "音声: ALSA {} {} Hz {} ch {format:?}、バッファ {buffer}、PCM 開始 {elapsed:.2} ms",
                            self.device, config.sample_rate.0, config.channels,
                        );
                        self.stream = Some(stream);
                        self.retry_at = None;
                    }
                    Err(error) => {
                        eprintln!(
                            "音声: ALSA PCM を開けません（{:.2} ms）: {error:#}",
                            began.elapsed().as_secs_f64() * 1000.0
                        );
                        self.mixer.stop_all_sounds();
                        self.retry_at = Some(Instant::now() + RETRY_DELAY);
                    }
                }
                // The worker may have noticed a call during ALSA negotiation.
                self.apply_suppression();
            }
        }
    }
}

/// Service just the host backend. Never advance the SWF, AVM timers or
/// the compositor's frame clock on an audio wakeup.
pub fn prepare_wait(player: &mut ruffle_core::Player) -> (i32, Option<Duration>) {
    let backend = player.audio_mut() as &mut dyn Any;
    let Some(audio) = backend.downcast_mut::<AlsaAudio>() else {
        return (-1, None);
    };
    audio.prepare_wait()
}

impl AlsaAudio {
    fn prepare_wait(&mut self) -> (i32, Option<Duration>) {
        let fd = self.suppression.prepare_wait();
        self.update_output(Instant::now());
        // The mixer can finish on the cpal thread with no further frames.
        // Check only while playing, then sleep until the exact idle deadline.
        let timeout = self.stream.as_ref().map(|_| match self.lifetime.idle_since {
            None => Duration::from_millis(100),
            Some(since) => (since + IDLE_GRACE).saturating_duration_since(Instant::now()),
        });
        (fd, timeout)
    }
}

fn write_buffer<T: cpal::Sample>(
    buffer: &mut [T],
    channels: usize,
    audible: bool,
    mix: impl FnOnce(&mut [T]),
) {
    if !audible {
        buffer.fill(T::EQUILIBRIUM);
        return;
    }
    if channels <= 2 {
        mix(buffer);
        return;
    }

    // A fallback PCM may require surround channels. Fill front left/right
    // from the stereo mixer and leave all other channels silent.
    let frames = buffer.len() / channels;
    mix(&mut buffer[..frames * 2]);
    for frame in (0..frames).rev() {
        let left = buffer[frame * 2];
        let right = buffer[frame * 2 + 1];
        let start = frame * channels;
        buffer[start] = left;
        buffer[start + 1] = right;
        buffer[start + 2..start + channels].fill(T::EQUILIBRIUM);
    }
}

fn mix_unsigned<T: cpal::FromSample<i16>>(
    proxy: &AudioMixerProxy,
    buffer: &mut [T],
    scratch: &mut Vec<i16>,
) {
    scratch.resize(buffer.len(), 0);
    proxy.mix(scratch);
    for (sample, mixed) in buffer.iter_mut().zip(scratch) {
        *sample = T::from_sample_(*mixed);
    }
}

impl AudioBackend for AlsaAudio {
    fn play(&mut self) {
        self.playing = true;
    }

    fn pause(&mut self) {
        self.playing = false;
        self.mixer.stop_all_sounds();
        self.close_output("プレーヤー停止");
    }

    fn tick(&mut self) {
        self.update_output(Instant::now());
    }

    fn register_sound(&mut self, sound: &swf::Sound) -> Result<SoundHandle, RegisterError> {
        self.mixer.register_sound(sound)
    }

    fn register_mp3(&mut self, data: &[u8]) -> Result<SoundHandle, DecodeError> {
        self.mixer.register_mp3(data)
    }

    fn start_sound(
        &mut self,
        handle: SoundHandle,
        settings: &swf::SoundInfo,
    ) -> Result<SoundInstanceHandle, DecodeError> {
        if self.can_start_effect(Instant::now()) {
            self.mixer.start_sound(handle, settings)
        } else {
            // The manager sees no position for this handle and completes the
            // AVM1 Sound on its next update, without queuing any audio.
            Ok(self.mixer.discard_sound(handle))
        }
    }

    fn start_stream(
        &mut self,
        data: SwfSlice,
        info: &swf::SoundStreamHead,
    ) -> Result<SoundInstanceHandle, DecodeError> {
        // During initial D-Bus reads, a timeline can advance to its next
        // block. A delayed start from an old block would put it out of sync.
        if self.suppression.snapshot().state != Suppression::Clear || !self.can_start_effect(Instant::now()) {
            return Err(DecodeError::OutputUnavailable);
        }
        self.mixer.start_stream(data, info)
    }

    fn start_substream(
        &mut self,
        data: Substream,
        info: &SoundStreamInfo,
    ) -> Result<SoundInstanceHandle, DecodeError> {
        if self.suppression.snapshot().state != Suppression::Clear || !self.can_start_effect(Instant::now()) {
            return Err(DecodeError::OutputUnavailable);
        }
        self.mixer.start_substream(data, info)
    }

    fn stop_sound(&mut self, handle: SoundInstanceHandle) {
        self.mixer.stop_sound(handle);
    }

    fn stop_all_sounds(&mut self) {
        self.mixer.stop_all_sounds();
    }

    fn get_sound_position(&self, handle: SoundInstanceHandle) -> Option<f64> {
        self.mixer.get_sound_position(handle)
    }

    fn get_stream_position(&self, handle: SoundInstanceHandle) -> Option<f64> {
        self.stream.as_ref()?;
        if self.stream_audio_suppressed() {
            return None;
        }
        self.mixer.get_sound_position(handle)
    }

    fn stream_audio_suppressed(&self) -> bool {
        let snapshot = self.suppression.snapshot();
        snapshot.state == Suppression::Active || snapshot.generation != self.generation
    }

    fn stream_generation(&self) -> usize {
        self.generation
    }

    fn get_sound_duration(&self, handle: SoundHandle) -> Option<FloatDuration> {
        self.mixer.get_sound_duration(handle)
    }

    fn get_sound_size(&self, handle: SoundHandle) -> Option<u32> {
        self.mixer.get_sound_size(handle)
    }

    fn get_sound_format(&self, handle: SoundHandle) -> Option<&swf::SoundFormat> {
        self.mixer.get_sound_format(handle)
    }

    fn set_sound_transform(&mut self, handle: SoundInstanceHandle, transform: SoundTransform) {
        self.mixer.set_sound_transform(handle, transform);
    }

    fn get_sound_peak(&mut self, handle: SoundInstanceHandle) -> Option<[f32; 2]> {
        self.mixer.get_sound_peak(handle)
    }

    fn volume(&self) -> f32 {
        self.mixer.volume()
    }

    fn set_volume(&mut self, volume: f32) {
        self.mixer.set_volume(volume);
    }

    fn get_sample_history(&self) -> [[f32; 2]; 1024] {
        self.mixer.get_sample_history()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn effect(backend: &mut AlsaAudio) -> SoundInstanceHandle {
        let handle = backend
            .register_sound(&swf::Sound {
                id: 1,
                format: swf::SoundFormat {
                    compression: swf::AudioCompression::Uncompressed,
                    sample_rate: 11_025,
                    is_stereo: false,
                    is_16_bit: false,
                },
                num_samples: 1102,
                data: &[160; 1102],
            })
            .unwrap();
        let settings = swf::SoundInfo {
            event: swf::SoundEvent::Event,
            in_sample: None,
            out_sample: None,
            num_loops: 1,
            envelope: None,
        };
        backend.start_sound(handle, &settings).unwrap()
    }

    #[test]
    fn fallback_retimes_an_already_queued_sound() {
        let mut backend = AlsaAudio::new("default", true, AudioSuppression::default());
        for (channels, rate) in [(1, 22_050), (2, 48_000)] {
            let instance = effect(&mut backend);
            backend.mixer.set_output_format(channels, rate);
            let mut samples = vec![0_i16; rate as usize / 8 * usize::from(channels)];
            backend.mixer.proxy().mix(&mut samples);
            let frames = samples.iter().filter(|&&s| s != 0).count() / usize::from(channels);
            assert!(frames.abs_diff(rate as usize / 10) < 16, "{rate}: {frames}");
            assert_eq!(backend.get_sound_position(instance), None);
        }
    }

    #[test]
    fn keeps_pcm_for_the_grace_period_and_reopens_for_new_audio() {
        use PcmAction::*;
        let t = Instant::now();
        let mut state = PcmLifetime::default();
        assert_eq!(state.update(t, false, false, Suppression::Clear), Keep);
        assert_eq!(state.update(t, false, true, Suppression::Pending), Keep);
        assert_eq!(state.update(t, false, true, Suppression::Clear), Open);
        assert_eq!(state.update(t, true, false, Suppression::Clear), Keep);
        let almost = t + IDLE_GRACE - Duration::from_millis(1);
        assert_eq!(state.update(almost, true, false, Suppression::Clear), Keep);
        assert_eq!(state.update(almost, true, true, Suppression::Clear), Keep);
        let next_idle = t + IDLE_GRACE;
        assert_eq!(state.update(next_idle, true, false, Suppression::Clear), Keep);
        let close_at = next_idle + IDLE_GRACE;
        assert_eq!(state.update(close_at, true, false, Suppression::Clear), CloseIdle);
        assert_eq!(state.update(close_at, false, true, Suppression::Clear), Open);
    }

    #[test]
    fn brief_mute_wakes_poll_and_discards_the_previous_generation_without_a_tick() {
        let suppression = AudioSuppression::for_test();
        let mut backend = AlsaAudio::new("default", true, suppression.clone());
        let (fd, timeout) = backend.prepare_wait();
        assert_eq!(timeout, None);
        let live = effect(&mut backend);
        let generation = backend.stream_generation();
        suppression.set_for_test(Suppression::Active);
        suppression.set_for_test(Suppression::Clear);
        let mut wake = libc::pollfd { fd, ..crate::UNUSED_FD };
        assert_eq!(unsafe { libc::poll(&mut wake, 1, 0) }, 1);
        assert_eq!(wake.revents, libc::POLLIN);
        assert!(backend.stream_audio_suppressed());
        assert_eq!(backend.prepare_wait(), (fd, None));
        assert_ne!(backend.stream_generation(), generation);
        assert_eq!(backend.get_sound_position(live), None);
        assert_eq!(unsafe { libc::poll(&mut wake, 1, 0) }, 0);
        assert!(!backend.stream_audio_suppressed());
        let next = effect(&mut backend);
        assert!(backend.get_sound_position(next).is_some());
    }

    #[test]
    fn suppression_closes_immediately_and_discards_effects() {
        let mut backend = AlsaAudio::new("default", true, AudioSuppression::default());
        let live = effect(&mut backend);
        assert!(backend.get_sound_position(live).is_some());
        assert!(backend.get_stream_position(live).is_none());
        backend.suppression = AudioSuppression::for_test();
        backend.suppression.set_for_test(Suppression::Active);
        let dropped = effect(&mut backend);
        assert!(backend.get_sound_position(dropped).is_none());
        assert_ne!(dropped, effect(&mut backend));
        let now = Instant::now();
        assert_eq!(
            backend.lifetime.update(now, true, true, Suppression::Active),
            PcmAction::Suppress
        );
        backend.update_output(now);
        backend.suppression.set_for_test(Suppression::Clear);
        backend.update_output(now);
        assert!(!backend.mixer.has_active_sounds());
        assert!(backend.get_sound_position(live).is_none());
        assert!(backend.stream.is_none());
        let next = effect(&mut backend);
        assert!(backend.get_sound_position(next).is_some());
    }
}
