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
#[cfg(test)]
mod tests {
    use super::*;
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
