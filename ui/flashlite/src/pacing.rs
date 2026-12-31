// SPDX-License-Identifier: MIT OR Apache-2.0
use std::time::{Duration, Instant};
/// A render can only be scheduled after the compositor grants a frame callback.
pub struct FramePacer {
    interval: Duration,
    next: Instant,
    callback: bool,
    suspended: bool,
}
impl FramePacer {
    pub fn new(fps: f64, now: Instant) -> Self {
        Self {
            interval: Duration::from_secs_f64(1.0 / fps.clamp(1.0, 120.0)),
            next: now,
            callback: false,
            suspended: false,
        }
    }
    pub fn callback(&mut self) {
        self.callback = true;
    }
    pub fn set_suspended(&mut self, value: bool, now: Instant) {
        self.suspended = value;
        if !value {
            self.next = now;
        }
    }
    /// None means wait indefinitely for events, not a periodic wakeup.
    pub fn wait(&self, now: Instant) -> Option<Duration> {
        if self.suspended || !self.callback {
            None
        } else {
            Some(self.next.saturating_duration_since(now))
        }
    }
    /// Nothing changed this frame: keep the frame callback, try again one interval later.
    pub fn skipped(&mut self, now: Instant) {
        self.next = now + self.interval;
    }
    pub fn presented(&mut self, now: Instant) {
        self.callback = false;
        self.next = now + self.interval;
    }
}
/// The getTimer() clock while the player shows frames. Some games time each frame with
/// getTimer() and scale their physics by it: buta2_2 sets a jump's speed from the time of the
/// frame it starts in, so a few milliseconds of jitter in when frames start made jumps
/// noticeably lower or higher. This clock moves by a smoothed frame time and is pulled
/// slowly towards real time, so it never drifts far from it.
pub struct FrameClock {
    last_real: Option<f64>,
    value: f64,
    step: f64,
}
impl FrameClock {
    /// More than this between two frames is a pause (suspend, a dialog): resync.
    const PAUSE_MS: f64 = 1000.0;
    pub fn new(fps: f64) -> Self {
        Self {
            last_real: None,
            value: 0.0,
            step: 1000.0 / fps.clamp(1.0, 120.0),
        }
    }
    /// The frame that starts at `real_ms` since the SWF was launched: what getTimer() shows.
    pub fn advance(&mut self, real_ms: f64) -> u32 {
        match self.last_real {
            Some(last) if real_ms - last <= Self::PAUSE_MS => {
                self.step += (real_ms - last - self.step) / 8.0;
                let next = self.value + self.step;
                let next = next + (real_ms - next) / 16.0;
                self.value = next.max(self.value);
            }
            _ => self.value = self.value.max(real_ms),
        }
        self.last_real = Some(real_ms);
        self.value as u32
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn clock_smooths_jitter_and_follows_real_time() {
        let mut c = FrameClock::new(30.0);
        let mut real = 0.0;
        let mut prev = c.advance(real);
        let mut steps = Vec::new();
        for i in 0..300 {
            // Frames 33 ms apart on average, starting up to +-8 ms off.
            real += 33.3 + if i % 2 == 0 { 8.0 } else { -8.0 };
            let t = c.advance(real);
            steps.push(t - prev);
            prev = t;
        }
        let late = &steps[100..];
        assert!(late.iter().all(|&d| (30..=37).contains(&d)), "{late:?}");
        assert!((prev as f64 - real).abs() < 20.0, "{prev} vs {real}");
    }
    #[test]
    fn clock_resyncs_after_a_pause() {
        let mut c = FrameClock::new(30.0);
        for i in 0..10 {
            c.advance(i as f64 * 33.0);
        }
        assert_eq!(c.advance(5000.0), 5000);
        let next = c.advance(5033.0);
        assert!((30..=40).contains(&(next - 5000)), "{next}");
    }
    #[test]
    fn idle_without_callback() {
        let now = Instant::now();
        let mut p = FramePacer::new(10.0, now);
        assert_eq!(p.wait(now), None);
        p.callback();
        assert_eq!(p.wait(now), Some(Duration::ZERO));
        p.presented(now);
        assert_eq!(p.wait(now + Duration::from_secs(10)), None);
        p.callback();
        assert_eq!(p.wait(now), Some(Duration::from_millis(100)));
        p.set_suspended(true, now);
        assert_eq!(p.wait(now), None);
    }
}
