// SPDX-License-Identifier: MIT OR Apache-2.0
//! The host's audio policy. Only the D-Bus worker reads the services.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Suppression {
    Clear,
    #[cfg(any(feature = "dbus", test))]
    Pending,
    Active,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Snapshot {
    pub state: Suppression,
    pub generation: usize,
}

#[cfg(any(feature = "dbus", test))]
mod policy {
    use super::Suppression;
    use std::time::Duration;

    #[derive(Clone, Copy, Debug, PartialEq, Eq)]
    pub enum Reading {
        Absent,
        Known(bool),
        Unavailable,
        Disconnected,
    }

    pub fn profile(value: &str) -> Reading {
        match value {
            "quiet" | "silent" => Reading::Known(true),
            "full" => Reading::Known(false),
            _ => Reading::Unavailable,
        }
    }

    pub fn calls(states: &[Option<i32>]) -> Reading {
        // MMCallState: DIALING through WAITING. Only TERMINATED (7)
        // and an empty list establish that all calls have ended.
        if !states.iter().all(|s| matches!(s, Some(1..=7))) {
            Reading::Unavailable
        } else {
            Reading::Known(states.iter().any(|s| matches!(s, Some(1..=6))))
        }
    }

    #[derive(Clone, Copy, Debug, PartialEq, Eq)]
    pub enum Next {
        Wait,
        Retry(Duration),
        Reconnect(Duration),
    }

    #[derive(Default)]
    pub struct Watch {
        blocked: bool,
        failures: u32,
    }

    impl Watch {
        pub fn observe(&mut self, reading: Reading) -> (Suppression, Next) {
            use Reading::*;
            let next = match reading {
                Absent | Known(_) => {
                    self.blocked = reading == Known(true);
                    self.failures = 0;
                    Next::Wait
                }
                Unavailable | Disconnected => {
                    // Until the first successful read, an unavailable bus
                    // must not permanently disable audio on desktop hosts.
                    let delay = Duration::from_millis(100 << self.failures);
                    self.failures = (self.failures + 1).min(6);
                    if reading == Disconnected {
                        Next::Reconnect(delay)
                    } else {
                        Next::Retry(delay)
                    }
                }
            };
            let state = if self.blocked {
                Suppression::Active
            } else {
                Suppression::Clear
            };
            (state, next)
        }
    }

    #[cfg(test)]
    mod tests {
        use super::*;
        use Next::*;
        use Reading::*;
        use Suppression::{Active, Clear};

        #[test]
        fn absent_service_and_explicit_release_clear_suppression() {
            let mut watch = Watch::default();
            for release in [Absent, profile("full"), calls(&[]), calls(&[Some(7), Some(7)])] {
                assert_eq!(watch.observe(profile("quiet")), (Active, Wait));
                assert_eq!(watch.observe(release), (Clear, Wait));
            }
            assert_eq!(profile("silent"), Known(true));
            for state in 1..=6 {
                assert_eq!(calls(&[Some(7), Some(state)]), Known(true));
            }
        }

        #[test]
        fn incomplete_readings_never_release_a_call() {
            let mut watch = Watch::default();
            assert_eq!(watch.observe(Unavailable), (Clear, Retry(Duration::from_millis(100))));
            assert_eq!(watch.observe(calls(&[Some(4)])), (Active, Wait));
            for reading in [calls(&[Some(7), None]), calls(&[Some(0)]), calls(&[Some(8)]),
                            profile("unknown"), Unavailable] {
                assert_eq!(reading, Unavailable);
                assert!(matches!(watch.observe(reading), (Active, Retry(_))));
            }
            assert_eq!(watch.observe(calls(&[Some(7)])), (Clear, Wait));
        }

        #[test]
        fn disconnect_preserves_state_and_backoff_until_a_valid_snapshot() {
            let mut watch = Watch::default();
            assert_eq!(watch.observe(Disconnected), (Clear, Reconnect(Duration::from_millis(100))));
            watch.observe(profile("silent"));
            for ms in [100, 200, 400, 800, 1600, 3200, 6400, 6400] {
                assert_eq!(watch.observe(Disconnected), (Active, Reconnect(Duration::from_millis(ms))));
            }
            assert_eq!(watch.observe(Unavailable), (Active, Retry(Duration::from_millis(6400))));
            assert_eq!(watch.observe(profile("full")), (Clear, Wait));
            assert_eq!(watch.observe(Disconnected), (Clear, Reconnect(Duration::from_millis(100))));
        }
    }
}

#[cfg(any(feature = "dbus", test))]
mod shared {
    use super::{Snapshot, Suppression};
    use std::{
        fs::File,
        io::{self, Read, Write},
        os::fd::FromRawFd,
        sync::atomic::{AtomicUsize, Ordering},
    };

    #[derive(Clone, Copy)]
    pub enum Service {
        Feedback,
        Modem,
    }

    // One atomic snapshot for both sources and the generation. A stream
    // opened before a brief mute must stay silent even after it clears.
    const FEEDBACK: usize = 1;
    const MODEM: usize = 2;
    const ACTIVE: usize = FEEDBACK | MODEM;
    const PENDING: usize = ACTIVE << 2;
    const GENERATION: usize = 1 << 4;

    pub struct Sources {
        word: AtomicUsize,
        pub wake: File,
    }

    impl Sources {
        pub fn new() -> io::Result<Self> {
            let fd = unsafe { libc::eventfd(0, libc::EFD_CLOEXEC | libc::EFD_NONBLOCK) };
            if fd < 0 {
                return Err(io::Error::last_os_error());
            }
            Ok(Self {
                word: AtomicUsize::new(PENDING),
                // SAFETY: eventfd returned a new descriptor owned only here.
                wake: unsafe { File::from_raw_fd(fd) },
            })
        }

        pub fn publish(&self, service: Service, state: Suppression) {
            let bit = match service {
                Service::Feedback => FEEDBACK,
                Service::Modem => MODEM,
            };
            // Both watches run on the same worker, the sole writer.
            let old = self.word.load(Ordering::Relaxed);
            let mut new = old & !(bit | (bit << 2));
            if state == Suppression::Active {
                new |= bit;
                if old & ACTIVE == 0 {
                    new = new.wrapping_add(GENERATION);
                }
            }
            if old != new {
                self.word.store(new, Ordering::Release);
                // write_all retries EINTR. A full counter is already readable.
                let _ = (&self.wake).write_all(&1_u64.to_ne_bytes());
            }
        }

        pub fn snapshot(&self) -> Snapshot {
            let word = self.word.load(Ordering::Acquire);
            Snapshot {
                state: if word & ACTIVE != 0 {
                    Suppression::Active
                } else if word & PENDING != 0 {
                    Suppression::Pending
                } else {
                    Suppression::Clear
                },
                generation: word / GENERATION,
            }
        }

        pub fn drain(&self) {
            // One eventfd read consumes all coalesced notifications.
            let _ = (&self.wake).read_exact(&mut [0; 8]);
        }
    }
}

#[derive(Clone, Default)]
pub struct AudioSuppression {
    #[cfg(any(feature = "dbus", test))]
    sources: Option<std::sync::Arc<shared::Sources>>,
}

impl AudioSuppression {
    pub fn start() -> Self {
        #[cfg(feature = "dbus")]
        match bus::start() {
            Ok(sources) => return Self { sources: Some(sources) },
            Err(error) => eprintln!("音声: 抑止の監視を開始できません: {error}"),
        }
        Self::default()
    }

    pub fn snapshot(&self) -> Snapshot {
        #[cfg(any(feature = "dbus", test))]
        if let Some(sources) = &self.sources {
            return sources.snapshot();
        }
        Snapshot { state: Suppression::Clear, generation: 0 }
    }

    pub fn prepare_wait(&self) -> i32 {
        #[cfg(any(feature = "dbus", test))]
        if let Some(sources) = &self.sources {
            use std::os::fd::AsRawFd;
            // Drain before sampling so a racing change is either observed
            // immediately or leaves the fd readable for poll.
            sources.drain();
            return sources.wake.as_raw_fd();
        }
        -1
    }

    #[cfg(test)]
    pub fn for_test() -> Self {
        use shared::{Service, Sources};
        let sources = Sources::new().unwrap();
        sources.publish(Service::Modem, Suppression::Clear);
        sources.publish(Service::Feedback, Suppression::Clear);
        Self { sources: Some(sources.into()) }
    }

    #[cfg(test)]
    pub fn set_for_test(&self, state: Suppression) {
        self.sources.as_ref().unwrap().publish(shared::Service::Feedback, state);
    }
}

#[cfg(feature = "dbus")]
mod bus {
    use super::{
        policy::{self, Next, Reading, Watch},
        shared::{Service, Sources},
    };
    use futures::{FutureExt, StreamExt, future::join_all};
    use std::{
        collections::{HashMap, HashSet},
        sync::Arc,
        time::Duration,
    };
    use zbus::{
        Connection, MatchRule, Message, MessageStream, OwnedObjectPath, OwnedVariant,
        connection::Builder,
        fdo::{self, DBusProxy, ManagedObjects},
        message::Type,
        names::{BusName, UniqueName},
    };
    use zruntime::SharedRuntime;
    const FEEDBACK: &str = "org.sigxcpu.Feedback";
    const FEEDBACK_PATH: &str = "/org/sigxcpu/Feedback";
    const MM: &str = "org.freedesktop.ModemManager1";
    const MM_PATH: &str = "/org/freedesktop/ModemManager1";
    const VOICE: &str = "org.freedesktop.ModemManager1.Modem.Voice";
    const CALL: &str = "org.freedesktop.ModemManager1.Call";
    const OBJECT_MANAGER: &str = "org.freedesktop.DBus.ObjectManager";
    const PROPERTIES: &str = "org.freedesktop.DBus.Properties";
    const TIMEOUT: Duration = Duration::from_secs(2);

    pub(super) fn start() -> std::io::Result<Arc<Sources>> {
        let sources = Arc::new(Sources::new()?);
        let worker = sources.clone();
        std::thread::Builder::new()
            .name("audio-dbus".into())
            .spawn(move || {
                let Ok(runtime) = SharedRuntime::new() else {
                    for service in [Service::Feedback, Service::Modem] {
                        worker.publish(service, super::Suppression::Clear);
                    }
                    eprintln!("音声: D-Bus の監視を開始できません");
                    return;
                };
                runtime.block_on(async {
                    futures::join!(
                        Service::Feedback.watch(&worker, &runtime),
                        Service::Modem.watch(&worker, &runtime),
                    );
                });
            })?;
        Ok(sources)
    }

    impl Service {
        fn name(self) -> &'static str {
            match self {
                Self::Feedback => FEEDBACK,
                Self::Modem => MM,
            }
        }

        async fn watch(self, sources: &Sources, runtime: &SharedRuntime) {
            let mut watch = Watch::default();
            let mut reported_missing = false;
            loop {
                // Keep policy state across connections. Failure of either
                // subscription invalidates the pair and requires a fresh read.
                let _ = self.run(sources, runtime, &mut watch, &mut reported_missing).await;
                let (state, Next::Reconnect(delay)) = watch.observe(Reading::Disconnected) else {
                    unreachable!()
                };
                sources.publish(self, state);
                runtime.sleep(delay).await;
            }
        }

        async fn subscribe(self) -> zbus::Result<(Connection, MessageStream, MessageStream)> {
            let builder = match self {
                Self::Feedback => Builder::session(),
                Self::Modem => Builder::system(),
            };
            let conn = builder.method_timeout(TIMEOUT).build().await?;
            // Subscribe before reading. Signals during a snapshot cause a
            // fresh read, including on owner loss or replacement.
            let owners = MatchRule::builder()
                .msg_type(Type::Signal)
                .sender("org.freedesktop.DBus")
                .interface("org.freedesktop.DBus")
                .member("NameOwnerChanged")
                .arg(0, self.name())
                .build()?;
            let changes = MatchRule::builder()
                .msg_type(Type::Signal)
                .sender(self.name());
            let changes = match self {
                Self::Feedback => changes
                    .path(FEEDBACK_PATH)
                    .interface(PROPERTIES)
                    .member("PropertiesChanged"),
                Self::Modem => changes.path_namespace(MM_PATH),
            }
            .build()?;
            let owners = MessageStream::for_match_rule(owners, &conn, None).await?;
            let changes = MessageStream::for_match_rule(changes, &conn, None).await?;
            Ok((conn, owners, changes))
        }

        async fn run(
            self,
            sources: &Sources,
            runtime: &SharedRuntime,
            watch: &mut Watch,
            reported_missing: &mut bool,
        ) -> anyhow::Result<()> {
            let (conn, mut owners, mut changes) = runtime.timeout(TIMEOUT, self.subscribe()).await??;
            let bus = DBusProxy::new(&conn).await?;
            let name = BusName::try_from(self.name())?;
            let mut next = Next::Retry(Duration::ZERO);
            loop {
                // Listen even during a slow Get. A signal invalidates the
                // in-flight snapshot, so an old reply cannot clear a new mute.
                let action = next;
                let refresh = async {
                    match action {
                        Next::Wait => std::future::pending().await,
                        Next::Retry(delay) if !delay.is_zero() => runtime.sleep(delay).await,
                        Next::Retry(_) => {}
                        Next::Reconnect(_) => unreachable!(),
                    }
                    match bus.get_name_owner(name.clone()).await {
                        // Address a single owner without activating a stopped service.
                        Ok(owner) => self.snapshot(&conn, &owner).await.unwrap_or(Reading::Unavailable),
                        Err(fdo::Error::NameHasNoOwner(_)) => Reading::Absent,
                        Err(_) => Reading::Unavailable,
                    }
                };
                let reading = futures::select_biased! {
                    change = self.next_change(&mut owners, &mut changes).fuse() => {
                        let Some(block) = change else { return Ok(()) };
                        if block {
                            // A short interval may already be over by the next Get.
                            // Never clear from a signal alone.
                            sources.publish(self, watch.observe(Reading::Known(true)).0);
                        }
                        next = Next::Retry(Duration::ZERO);
                        continue;
                    }
                    reading = refresh.fuse() => reading,
                };
                if reading == Reading::Absent && matches!(self, Self::Modem) && !*reported_missing {
                    eprintln!("音声: ModemManager が見つかりません（通話による抑止なし）");
                    *reported_missing = true;
                }
                let (state, action) = watch.observe(reading);
                sources.publish(self, state);
                next = action;
            }
        }

        async fn next_change(
            self,
            owners: &mut MessageStream,
            changes: &mut MessageStream,
        ) -> Option<bool> {
            loop {
                // stream::select would keep waiting after one subscription ends.
                let signal = futures::select! {
                    signal = owners.next() => signal,
                    signal = changes.next() => signal,
                };
                let signal = signal?.ok()?;
                if let Some(block) = self.change(&signal) {
                    return Some(block);
                }
            }
        }

        async fn snapshot(self, conn: &Connection, owner: &UniqueName<'_>) -> zbus::Result<Reading> {
            match self {
                Self::Feedback => {
                    let value = property(conn, owner, FEEDBACK_PATH, FEEDBACK, "Profile").await?;
                    Ok(policy::profile(<&str>::try_from(&value)?))
                }
                Self::Modem => {
                    let objects: ManagedObjects = conn
                        .call_method(
                            Some(owner.as_str()),
                            MM_PATH,
                            Some(OBJECT_MANAGER),
                            "GetManagedObjects",
                            &(),
                        )
                        .await?
                        .body()
                        .deserialize()?;
                    let mut calls = HashSet::new();
                    for (path, interfaces) in objects {
                        if let Some(voice) = interfaces.get(VOICE) {
                            let value = match voice.get("Calls") {
                                Some(value) => value.try_clone()?,
                                None => property(conn, owner, path.as_str(), VOICE, "Calls").await?,
                            };
                            calls.extend(Vec::<OwnedObjectPath>::try_from(value)?);
                        }
                    }
                    let states = join_all(calls.iter().map(|path| async {
                        let state = property(conn, owner, path.as_str(), CALL, "State").await.ok()?;
                        i32::try_from(state).ok()
                    })).await;
                    Ok(policy::calls(&states))
                }
            }
        }

        // None: unrelated. Some(false): re-read. Some(true): suppress now
        // and then re-read all properties, including any other calls.
        fn change(self, message: &Message) -> Option<bool> {
            let header = message.header();
            let interface = header.interface().map(|name| name.as_str());
            let member = header.member().map(|name| name.as_str());
            match (interface, member) {
                (Some("org.freedesktop.DBus"), Some("NameOwnerChanged")) => Some(false),
                (Some(CALL), Some("StateChanged")) if matches!(self, Self::Modem) => {
                    let (_, state, _) = message.body().deserialize::<(i32, i32, u32)>().ok()?;
                    Some(policy::calls(&[Some(state)]) == Reading::Known(true))
                }
                (Some(OBJECT_MANAGER), Some("InterfacesAdded")) if matches!(self, Self::Modem) => {
                    type Interfaces = HashMap<String, HashMap<String, OwnedVariant>>;
                    let (_, interfaces) = message.body().deserialize::<(OwnedObjectPath, Interfaces)>().ok()?;
                    let state = interfaces.get(CALL)
                        .and_then(|props| props.get("State"))
                        .and_then(|value| i32::try_from(value).ok());
                    Some(policy::calls(&[state]) == Reading::Known(true))
                }
                (Some(OBJECT_MANAGER), Some("InterfacesRemoved"))
                | (Some(VOICE), Some("CallAdded" | "CallDeleted"))
                    if matches!(self, Self::Modem) => Some(false),
                (Some(PROPERTIES), Some("PropertiesChanged")) => {
                    let (interface, changed, invalidated) = message
                        .body()
                        .deserialize::<(String, HashMap<String, OwnedVariant>, Vec<String>)>().ok()?;
                    let key = match (self, interface.as_str()) {
                        (Self::Feedback, FEEDBACK) => "Profile",
                        (Self::Modem, VOICE) => "Calls",
                        (Self::Modem, CALL) => "State",
                        _ => return None,
                    };
                    if let Some(value) = changed.get(key) {
                        return Some(match key {
                            "Profile" => <&str>::try_from(value)
                                .is_ok_and(|v| policy::profile(v) == Reading::Known(true)),
                            "State" => policy::calls(&[i32::try_from(value).ok()]) == Reading::Known(true),
                            _ => false,
                        });
                    }
                    invalidated.iter().any(|k| k == key).then_some(false)
                }
                _ => None,
            }
        }
    }

    async fn property(
        conn: &Connection,
        owner: &UniqueName<'_>,
        path: &str,
        interface: &str,
        name: &str,
    ) -> zbus::Result<OwnedVariant> {
        conn.call_method(
            Some(owner.as_str()),
            path,
            Some(PROPERTIES),
            "Get",
            &(interface, name),
        )
        .await?
        .body()
        .deserialize()
    }

    #[cfg(test)]
    mod tests {
        use super::*;

        #[test]
        fn reacts_to_relevant_changed_and_invalidated_properties() -> zbus::Result<()> {
            let profile = Message::signal(FEEDBACK_PATH, PROPERTIES, "PropertiesChanged")
                .build(&(FEEDBACK, HashMap::<String, OwnedVariant>::new(), vec!["Profile"]))?;
            assert_eq!(Service::Feedback.change(&profile), Some(false));
            assert_eq!(Service::Modem.change(&profile), None);

            let state = Message::signal(MM_PATH, PROPERTIES, "PropertiesChanged")
                .build(&(CALL, HashMap::from([("State", OwnedVariant::from(4_i32))]), Vec::<String>::new()))?;
            assert_eq!(Service::Modem.change(&state), Some(true));
            assert_eq!(Service::Feedback.change(&state), None);
            let ringing = Message::signal(MM_PATH, CALL, "StateChanged")
                .build(&(0_i32, 3_i32, 0_u32))?;
            assert_eq!(Service::Modem.change(&ringing), Some(true));
            Ok(())
        }
    }
}
