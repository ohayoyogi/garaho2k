//! Ruffle's own sounds (PCM/ADPCM/MP3) to ALSA through cpal. The mixer runs on cpal's
//! callback thread, so rendering never waits for audio.
use anyhow::{Context, Result, anyhow, bail};
use cpal::traits::{DeviceTrait, HostTrait, StreamTrait};
use ruffle_core::backend::audio::{
    AudioBackend, AudioMixer, DecodeError, RegisterError, SoundHandle, SoundInstanceHandle,
    SoundStreamInfo, SoundTransform, swf,
};
use ruffle_core::impl_audio_mixer_backend;
use std::time::{Duration, Instant};

pub struct AlsaAudio {
    stream: cpal::Stream,
    mixer: AudioMixer,
}

impl AlsaAudio {
    /// `device` is an ALSA PCM name as cpal lists it ("default", "plughw:CARD=...,DEV=0", ...).
    pub fn open(device: &str, pace_headless: bool) -> Result<Self> {
        let host = cpal::default_host();
        let dev = if device == "default" {
            host.default_output_device()
        } else {
            host.output_devices()?
                .find(|d| d.name().ok().as_deref() == Some(device))
        }
        .with_context(|| format!("ALSA の出力先が見つかりません: {device}"))?;
        let supported = dev.default_output_config()?;
        let format = supported.sample_format();
        let config = cpal::StreamConfig::from(supported);
        let mixer = AudioMixer::new(config.channels as u8, config.sample_rate.0);
        let proxy = mixer.proxy();
        let err = |e| eprintln!("音声出力のエラー: {e}");
        // A file PCM backed by null accepts buffers immediately. Keep the
        // headless capture clock running at the sample rate even in that case.
        let mut next_buffer = Instant::now();
        let samples_per_second = f64::from(config.sample_rate.0) * f64::from(config.channels);
        let mut pace = move |samples: usize| {
            if pace_headless {
                std::thread::sleep(next_buffer.saturating_duration_since(Instant::now()));
                let interval = Duration::from_secs_f64(samples as f64 / samples_per_second);
                next_buffer = (next_buffer + interval).max(Instant::now());
            }
        };
        let stream = match format {
            cpal::SampleFormat::F32 => dev.build_output_stream(
                &config,
                move |b, _| {
                    pace(b.len());
                    proxy.mix::<f32>(b);
                },
                err,
                None,
            ),
            cpal::SampleFormat::I16 => dev.build_output_stream(
                &config,
                move |b, _| {
                    pace(b.len());
                    proxy.mix::<i16>(b);
                },
                err,
                None,
            ),
            f => bail!("未対応のサンプル形式: {f:?}"),
        }
        .map_err(|e| anyhow!(e))?;
        stream.play()?;
        eprintln!(
            "音声: ALSA {} {} Hz {} ch",
            dev.name().unwrap_or_default(),
            config.sample_rate.0,
            config.channels
        );
        Ok(Self { stream, mixer })
    }
}

impl AudioBackend for AlsaAudio {
    impl_audio_mixer_backend!(mixer);

    fn play(&mut self) {
        let _ = self.stream.play();
    }

    fn pause(&mut self) {
        let _ = self.stream.pause();
    }
}
