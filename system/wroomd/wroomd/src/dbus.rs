use crate::context::StateContext;
use crate::devices::{
    Action, CallID, CallStatus, CardStatus, CodeKind, DataConfigIpv4, DataConfigIpv6,
    DataNetworkID, DataNetworkStatus, PortID, SlotID, SlotStatus,
};
use crate::devices::sms::Message;
use crate::devices::ActionError;
use log::{debug, info, warn};
use std::io::Write;
use zbus::SignalContext;
use std::collections::HashMap;
use zbus::{dbus_interface, Connection};

pub fn fmt_path(id: impl std::fmt::Display) -> String {
    format!("/de/abscue/obp/Wroomd/{id}")
}

pub struct Manager;

#[dbus_interface(name = "de.abscue.obp.Wroomd")]
impl Manager {
    #[dbus_interface(property)]
    fn version(&self) -> String {
        String::from(env!("CARGO_PKG_VERSION"))
    }
}

#[derive(Debug, zbus::DBusError)]
#[dbus_error(prefix = "de.abscue.obp.Wroomd")]
enum Error {
    #[dbus_error(zbus_error)]
    ZBus(zbus::Error),
    Internal(String),
    NoCard(String),
    AlreadyVerified(String),
    InvalidCode(String),
}

/// Run an action that waits for the modem in its own task, so that a D-Bus method can
/// return at once: zbus answers nothing else on the object server while a method call is
/// pending, and a lost modem response would block it for good. A failure is logged.
fn spawn_action(ctx: &StateContext<()>, act: Action) {
    let ctx = ctx.clone();
    tokio::spawn(async move {
        let what = format!("{act:?}");
        if let Err(e) = ctx.action(act).await {
            warn!("{what}: {e}");
        }
    });
}

pub struct Slot {
    ctx: StateContext<()>,
    id: SlotID,
    status: SlotStatus,
}

fn parse_code_kind(code_kind: &str) -> Result<CodeKind, Error> {
    match code_kind {
        "pin1" => Ok(CodeKind::PIN1),
        "pin2" => Ok(CodeKind::PIN2),
        "upin" => Ok(CodeKind::UPIN),
        s => Err(Error::InvalidCode(format!(
            "value '{s}' invalid for code_kind"
        ))),
    }
}

impl Slot {
    fn check_unlock_ability(&self, ck: &CodeKind) -> Result<(), Error> {
        if let Some(card) = &self.status.card {
            if let Some(code) = card.codes.iter().find(|code| *ck == code.kind) {
                if code.verified {
                    Err(Error::AlreadyVerified(format!("{ck} already unlocked")))
                } else {
                    Ok(())
                }
            } else {
                Err(Error::InvalidCode(String::from("not supported by card")))
            }
        } else {
            Err(Error::NoCard(String::from("card not present")))
        }
    }
}

#[dbus_interface(name = "de.abscue.obp.Wroomd.Slot")]
impl Slot {
    async fn activate(&self) -> Result<(), Error> {
        self.ctx
            .action(Action::ActivateCard(self.id.clone()))
            .await
            .map_err(|err| Error::Internal(err.to_string()))
    }
    async fn deactivate(&self) -> Result<(), Error> {
        self.ctx
            .action(Action::DeactivateCard(self.id.clone()))
            .await
            .map_err(|err| Error::Internal(err.to_string()))
    }
    async fn unlock(&self, code_kind: String, code: String) -> Result<(), Error> {
        let ck = parse_code_kind(&code_kind)?;
        debug!("unlock {:#?} with {code}", ck);
        self.check_unlock_ability(&ck)?;
        self.ctx
            .action(Action::UnlockCard {
                slot: self.id.clone(),
                code_kind: ck,
                code,
            })
            .await
            .map_err(|err| Error::Internal(err.to_string()))
    }
    async fn unblock(&self, code_kind: String, puk: String, new_code: String) -> Result<(), Error> {
        let ck = parse_code_kind(&code_kind)?;
        debug!("unblock {:#?} with puk {puk} and new code {new_code}", ck);
        self.check_unlock_ability(&ck)?;
        self.ctx
            .action(Action::UnblockCard {
                slot: self.id.clone(),
                code_kind: ck,
                puk,
                new_code,
            })
            .await
            .map_err(|err| Error::Internal(err.to_string()))
    }
    async fn dial(&self, number: String) -> Result<(), Error> {
        debug!("dial {number}");
        self.ctx
            .action(Action::Dial {
                slot: self.id.clone(),
                number,
            })
            .await
            .map_err(|err| Error::Internal(err.to_string()))
    }

    /// Return an opaque reference immediately. MessageSending precedes dispatch;
    /// MessageSent reports the final QMI outcome. Never retry a timed-out request.
    async fn send_message(&self, number: String, text: String,
        #[zbus(signal_context)] sc: SignalContext<'_>) -> Result<String, Error> {
        use std::io::Read;
        let mut random = [0u8; 16];
        std::fs::File::open("/dev/urandom").and_then(|mut f| f.read_exact(&mut random))
            .map_err(|e| Error::Internal(e.to_string()))?;
        let reference: String = random.iter().map(|b| format!("{b:02x}")).collect();
        let pdus = crate::devices::sms::encode_submit(&number, &text, random[0]).map_err(Error::Internal)?;
        let parts = pdus.len();
        Self::message_sending(&sc, &reference, &number, &text).await?;
        let conn = sc.connection().clone();
        let path = sc.path().to_owned();
        let ctx = self.ctx.clone();
        let slot = self.id.clone();
        let result_ref = reference.clone();
        tokio::spawn(async move {
            let result = ctx.action(Action::SendMessage { slot, pdus }).await;
            let success = result.is_ok();
            let detail = match result {
                Ok(()) => format!("QMI 0; {parts}/{parts}通受付済み"),
                Err(e) => e.to_string(),
            };
            info!("SMS {result_ref}: {detail}");
            if let Ok(sc) = SignalContext::new(&conn, path) {
                if let Err(e) = Slot::message_sent(&sc, &result_ref, &number, &text, success, &detail).await {
                    warn!("SMS result signal failed: {e}");
                }
            }
        });
        Ok(reference)
    }
    #[dbus_interface(signal)]
    async fn message_sending(ctx: &SignalContext<'_>, reference: &str, number: &str, text: &str) -> zbus::Result<()>;
    #[dbus_interface(signal)]
    async fn message_sent(ctx: &SignalContext<'_>, reference: &str, number: &str, text: &str,
        success: bool, detail: &str) -> zbus::Result<()>;

    /// While the screen is off nothing shows the network state: with `on`, the modem stops
    /// reporting serving system, signal and operator changes (each would wake a sleeping
    /// phone). Turning it off again re-reads the current state. Calls and SMS still come in.
    ///
    /// It returns at once: the object server would answer nothing else while waiting for
    /// the modem, and a lost response would block it for good.
    async fn set_power_save(&self, on: bool) {
        debug!("power save {on}");
        spawn_action(&self.ctx, Action::SetPowerSave { slot: self.id.clone(), on });
    }
    /// Turn the radio off (the modem in low power mode, as in airplane mode) or on again.
    /// Data calls end with it. This turns the whole modem, not just this slot.
    /// It returns at once, like SetPowerSave; a failure is only logged.
    async fn set_radio_power(&self, on: bool) {
        debug!("radio power {on}");
        spawn_action(&self.ctx, Action::SetRadioPower { slot: self.id.clone(), on });
    }
    /// A received SMS. `time` is the service centre time stamp ("YYYY-MM-DD hh:mm:ss+hh:mm");
    /// `part` is (reference, total, number) for a part of a longer message, else (0, 0, 0).
    #[dbus_interface(signal)]
    async fn message_received(
        ctx: &SignalContext<'_>,
        sender: &str,
        text: &str,
        time: &str,
        part: (u16, u8, u8),
    ) -> zbus::Result<()>;

    #[dbus_interface(property)]
    fn card_present(&self) -> bool {
        self.status.card.is_some()
    }
    #[dbus_interface(property)]
    fn priority(&self) -> u32 {
        match &self.status.card {
            Some(CardStatus { priority, .. }) => *priority,
            None => 0,
        }
    }
    #[dbus_interface(property)]
    fn lock(&self) -> String {
        match &self.status.card {
            Some(CardStatus { lock, .. }) => lock.to_string(),
            None => String::from("none"),
        }
    }
    #[dbus_interface(property)]
    fn codes(&self) -> Vec<(String, (bool, u32, u32))> {
        match &self.status.card {
            Some(CardStatus { codes, .. }) => codes
                .iter()
                .map(|code| {
                    (
                        code.kind.to_string(),
                        (
                            code.verified,
                            code.retries as u32,
                            code.unblock_retries as u32,
                        ),
                    )
                })
                .collect(),
            None => vec![],
        }
    }
    #[dbus_interface(property)]
    fn signal(&self) -> u32 {
        self.status.network.signal as u32
    }
    #[dbus_interface(property)]
    fn network_state(&self) -> String {
        self.status.network.state.to_string()
    }
    #[dbus_interface(property)]
    fn network_technology(&self) -> String {
        self.status.network.technology.to_string()
    }
    #[dbus_interface(property)]
    fn network_operator(&self) -> String {
        self.status.network.operator.clone()
    }
    #[dbus_interface(property)]
    fn roaming(&self) -> bool {
        self.status.network.roaming
    }
}

pub async fn update_slot(
    conn: &Connection,
    ctx: &StateContext<()>,
    id: &SlotID,
    update: impl FnOnce(&SlotStatus) -> SlotStatus,
) -> zbus::Result<()> {
    let path = fmt_path(id);
    let srv = conn.object_server();
    match srv.interface::<_, Slot>(path.clone()).await {
        Ok(iface_ref) => {
            debug!("Found existing D-Bus interface for {path}");
            let mut iface = iface_ref.get_mut().await;
            let sc = iface_ref.signal_context();

            let new = update(&iface.status);

            let mut card_present_changed = false;
            let mut priority_changed = false;
            let mut lock_changed = false;
            let mut codes_changed = false;
            let mut signal_changed = false;
            let mut network_state_changed = false;
            let mut network_technology_changed = false;
            let mut network_operator_changed = false;
            let mut roaming_changed = false;

            if new.card.is_none() != iface.status.card.is_none() {
                card_present_changed = true;
                codes_changed = true;
            } else if let (Some(nc), Some(c)) = (&new.card, &iface.status.card) {
                if c.priority != nc.priority {
                    priority_changed = true;
                }
                if c.lock != nc.lock {
                    lock_changed = true;
                }
                if c.codes != nc.codes {
                    codes_changed = true;
                }
            }
            if new.network.signal != iface.status.network.signal {
                signal_changed = true;
            }
            if new.network.state != iface.status.network.state {
                network_state_changed = true;
            }
            if new.network.technology != iface.status.network.technology {
                network_technology_changed = true;
            }
            if new.network.operator != iface.status.network.operator {
                network_operator_changed = true;
            }
            if new.network.roaming != iface.status.network.roaming {
                roaming_changed = true;
            }

            iface.status = new;
            if card_present_changed {
                iface.card_present_changed(sc).await?;
            }
            if priority_changed {
                iface.priority_changed(sc).await?;
            }
            if lock_changed {
                iface.lock_changed(sc).await?;
            }
            if codes_changed {
                iface.codes_changed(sc).await?;
            }
            if signal_changed {
                iface.signal_changed(sc).await?;
            }
            if network_state_changed {
                iface.network_state_changed(sc).await?;
            }
            if network_technology_changed {
                iface.network_technology_changed(sc).await?;
            }
            if network_operator_changed {
                iface.network_operator_changed(sc).await?;
            }
            if roaming_changed {
                iface.roaming_changed(sc).await?;
            }
            Ok(())
        }
        Err(zbus::Error::InterfaceNotFound) => {
            info!("New slot at {path}");
            let default_status = SlotStatus::default();
            let status = update(&default_status);
            let iface = Slot {
                ctx: ctx.clone(),
                id: id.clone(),
                status,
            };
            srv.at(path, iface).await?;
            Ok(())
        }
        Err(err) => Err(err),
    }
}

pub struct Call {
    ctx: StateContext<()>,
    id: CallID,
    status: CallStatus,
}

#[dbus_interface(name = "de.abscue.obp.Wroomd.Call")]
impl Call {
    async fn accept(&self) -> Result<(), Error> {
        self.ctx
            .action(Action::Accept(self.id.clone()))
            .await
            .map_err(|err| Error::Internal(err.to_string()))
    }
    async fn hangup(&self) -> Result<(), Error> {
        self.ctx
            .action(Action::Hangup(self.id.clone()))
            .await
            .map_err(|err| Error::Internal(err.to_string()))
    }
    #[dbus_interface(property)]
    fn number(&self) -> String {
        self.status.number.clone()
    }
    #[dbus_interface(property)]
    fn direction(&self) -> String {
        self.status.direction.to_string()
    }
    #[dbus_interface(property)]
    fn state(&self) -> String {
        self.status.state.to_string()
    }
}

pub async fn update_call(
    conn: &Connection,
    ctx: &StateContext<()>,
    id: &CallID,
    update: impl FnOnce(&CallStatus) -> CallStatus,
) -> zbus::Result<()> {
    let path = fmt_path(id);
    let srv = conn.object_server();
    match srv.interface::<_, Call>(path.clone()).await {
        Ok(iface_ref) => {
            debug!("Found existing D-Bus interface for {path}");
            let mut iface = iface_ref.get_mut().await;
            let sc = iface_ref.signal_context();

            let new = update(&iface.status);

            let mut number_changed = false;
            let mut direction_changed = false;
            let mut state_changed = false;

            if new.number != iface.status.number {
                number_changed = true;
            }
            if new.direction != iface.status.direction {
                direction_changed = true;
            }
            if new.state != iface.status.state {
                state_changed = true;
            }

            iface.status = new;
            if number_changed {
                iface.number_changed(sc).await?;
            }
            if direction_changed {
                iface.direction_changed(sc).await?;
            }
            if state_changed {
                iface.state_changed(sc).await?;
            }
            Ok(())
        }
        Err(zbus::Error::InterfaceNotFound) => {
            info!("New call at {path}");
            let default_status = CallStatus::default();
            let status = update(&default_status);
            let iface = Call {
                ctx: ctx.clone(),
                id: id.clone(),
                status,
            };
            srv.at(path, iface).await?;
            Ok(())
        }
        Err(err) => Err(err),
    }
}

pub async fn remove_call(conn: &Connection, id: &CallID) -> zbus::Result<()> {
    let path = fmt_path(id);
    let srv = conn.object_server();
    match srv.remove::<Call, _>(path.clone()).await {
        Ok(_) => info!("Removed call at {path}"),
        Err(zbus::Error::InterfaceNotFound) => debug!("Call at {path} does not exist"),
        Err(err) => return Err(err),
    }
    Ok(())
}

/// WROOMD_NET_HOOK: a program that configures the interfaces of data networks. wroomd
/// runs it, one call at a time and in order, whenever a network's state or addresses
/// change, with the network's object path as its argument and the state in the
/// environment: WROOMD_APN and IPV4_/IPV6_ STATE, INTERFACE, ADDRESS (with the prefix
/// length), GATEWAY and DNS. Unset values are empty.
fn run_net_hook(path: &str, status: &DataNetworkStatus) {
    use std::sync::mpsc::{channel, Sender};
    use std::sync::{Mutex, OnceLock};
    type Job = (String, Vec<(&'static str, String)>);
    static HOOK: OnceLock<Option<Mutex<Sender<Job>>>> = OnceLock::new();
    let hook = HOOK.get_or_init(|| {
        let program = std::env::var("WROOMD_NET_HOOK").ok().filter(|p| !p.is_empty())?;
        let (tx, rx) = channel::<Job>();
        std::thread::spawn(move || {
            for (path, env) in rx {
                match std::process::Command::new(&program).arg(&path).envs(env).status() {
                    Ok(st) if st.success() => debug!("network hook for {path} done"),
                    Ok(st) => warn!("network hook for {path} failed: {st}"),
                    Err(e) => warn!("cannot run network hook {program}: {e}"),
                }
            }
        });
        Some(Mutex::new(tx))
    });
    let Some(tx) = hook else { return };
    fn opt(v: Option<impl ToString>) -> String {
        v.map(|v| v.to_string()).unwrap_or_default()
    }
    let (v4, v6) = (&status.config_ipv4, &status.config_ipv6);
    let env = vec![
        ("WROOMD_APN", status.apn.clone()),
        ("IPV4_STATE", status.state_ipv4.to_string()),
        ("IPV4_INTERFACE", opt(v4.ifname.as_ref())),
        ("IPV4_ADDRESS", opt(v4.addr)),
        ("IPV4_GATEWAY", opt(v4.gateway)),
        ("IPV4_DNS", opt(v4.dns)),
        ("IPV6_STATE", status.state_ipv6.to_string()),
        ("IPV6_INTERFACE", opt(v6.ifname.as_ref())),
        ("IPV6_ADDRESS", opt(v6.addr)),
        ("IPV6_GATEWAY", opt(v6.gateway)),
        ("IPV6_DNS", opt(v6.dns)),
    ];
    if let Ok(tx) = tx.lock() {
        if tx.send((path.to_owned(), env)).is_err() {
            warn!("network hook thread is gone");
        }
    }
}

pub struct Network {
    ctx: StateContext<()>,
    id: DataNetworkID,
    status: DataNetworkStatus,
}

#[dbus_interface(name = "de.abscue.obp.Wroomd.Network")]
impl Network {
    /// Start the network. It returns at once (see Slot.SetPowerSave): Ipv4State and
    /// Ipv6State tell whether the call came up, and a failure is only logged.
    async fn start(&self) {
        spawn_action(&self.ctx, Action::StartNetwork(self.id.clone(), None));
    }
    /// Start the network with this APN instead of the profile's (an empty one keeps it),
    /// returning at once like Start.
    async fn start_with_apn(&self, apn: String) {
        let apn = Some(apn).filter(|apn| !apn.is_empty());
        spawn_action(&self.ctx, Action::StartNetwork(self.id.clone(), apn));
    }
    async fn stop(&mut self, #[zbus(signal_context)] sc: SignalContext<'_>) -> Result<(), Error> {
        self.ctx
            .action(Action::StopNetwork(self.id.clone()))
            .await
            .map_err(|err| Error::Internal(err.to_string()))?;
        // reset status
        self.status = DataNetworkStatus {
            apn: self.status.apn.clone(),
            ..Default::default()
        };
        run_net_hook(&fmt_path(&self.id), &self.status);
        // The clients are gone, so no indication will report this.
        let _ = self.ipv4_state_changed(&sc).await;
        let _ = self.ipv6_state_changed(&sc).await;
        let _ = self.ipv4_changed(&sc).await;
        let _ = self.ipv6_changed(&sc).await;
        Ok(())
    }
    #[dbus_interface(property)]
    fn apn(&self) -> String {
        self.status.apn.clone()
    }
    #[dbus_interface(property)]
    fn ipv4_state(&self) -> String {
        self.status.state_ipv4.to_string()
    }
    #[dbus_interface(property)]
    fn ipv6_state(&self) -> String {
        self.status.state_ipv6.to_string()
    }
    #[dbus_interface(property)]
    fn ipv4(&self) -> HashMap<String, String> {
        let DataConfigIpv4 { ifname, addr, gateway, dns, .. } = &self.status.config_ipv4;
        [
            ("Interface", ifname.clone()),
            ("Address", addr.map(|n| n.to_string())),
            ("Gateway", gateway.map(|a| a.to_string())),
            ("DNS", dns.map(|a| a.to_string())),
        ]
        .into_iter()
        .filter_map(|(key, option)| option.map(move |value| (key.into(), value)))
        .collect()
    }
    #[dbus_interface(property)]
    fn ipv6(&self) -> HashMap<String, String> {
        let DataConfigIpv6 { ifname, addr, gateway, dns, .. } = &self.status.config_ipv6;
        [
            ("Interface", ifname.clone()),
            ("Address", addr.map(|n| n.to_string())),
            ("Gateway", gateway.map(|a| a.to_string())),
            ("DNS", dns.map(|a| a.to_string())),
        ]
        .into_iter()
        .filter_map(|(key, option)| option.map(move |value| (key.into(), value)))
        .collect()
    }
}

pub async fn update_net(
    conn: &Connection,
    ctx: &StateContext<()>,
    id: &DataNetworkID,
    ports: &HashMap<PortID, String>,
    update: impl FnOnce(&DataNetworkStatus) -> DataNetworkStatus,
) -> zbus::Result<()> {
    let path = fmt_path(id);
    let srv = conn.object_server();
    match srv.interface::<_, Network>(path.clone()).await {
        Ok(iface_ref) => {
            debug!("Found existing D-Bus interface for {path}");
            let mut iface = iface_ref.get_mut().await;
            let sc = iface_ref.signal_context();

            let new = update(&iface.status);

            let mut apn_changed = false;
            let mut ipv4_state_changed = false;
            let mut ipv6_state_changed = false;
            let mut ipv4_changed = false;
            let mut ipv6_changed = false;

            if new.apn != iface.status.apn {
                apn_changed = true;
            }
            if new.state_ipv4 != iface.status.state_ipv4 {
                ipv4_state_changed = true;
            }
            if new.state_ipv6 != iface.status.state_ipv6 {
                ipv6_state_changed = true;
            }
            if new.config_ipv4 != iface.status.config_ipv4 {
                ipv4_changed = true;
            }
            if new.config_ipv6 != iface.status.config_ipv6 {
                ipv6_changed = true;
            }

            iface.status = new.resolve_ports(ports);
            if ipv4_state_changed || ipv6_state_changed || ipv4_changed || ipv6_changed {
                run_net_hook(&path, &iface.status);
            }
            if apn_changed {
                iface.apn_changed(sc).await?;
            }
            if ipv4_state_changed {
                iface.ipv4_state_changed(sc).await?;
            }
            if ipv6_state_changed {
                iface.ipv6_state_changed(sc).await?;
            }
            if ipv4_changed {
                iface.ipv4_changed(sc).await?;
            }
            if ipv6_changed {
                iface.ipv6_changed(sc).await?;
            }
            Ok(())
        }
        Err(zbus::Error::InterfaceNotFound) => {
            info!("New network at {path}");
            let default_status = DataNetworkStatus::default();
            let status = update(&default_status);
            let iface = Network {
                ctx: ctx.clone(),
                id: id.clone(),
                status,
            };
            srv.at(path, iface).await?;
            Ok(())
        }
        Err(err) => Err(err),
    }
}

pub async fn remove_net(conn: &Connection, id: &DataNetworkID) -> zbus::Result<()> {
    let path = fmt_path(id);
    let srv = conn.object_server();
    match srv.remove::<Network, _>(path.clone()).await {
        Ok(_) => info!("Removed network at {path}"),
        Err(zbus::Error::InterfaceNotFound) => debug!("Network at {path} does not exist"),
        Err(err) => return Err(err),
    }
    Ok(())
}

fn json_string(s: &str) -> String {
    let mut out = String::from("\"");
    for c in s.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out.push('"');
    out
}

/// Keep the message (one JSON object per line in WROOMD_MESSAGES, by default
/// /var/lib/wroomd/messages.jsonl), then announce it. The network only gets its
/// acknowledgement after this succeeded, so a message is never lost: without one it
/// sends the message again later.
pub async fn message_received(conn: &Connection, id: &SlotID, msg: &Message) -> Result<(), ActionError> {
    let path = std::env::var("WROOMD_MESSAGES")
        .unwrap_or(String::from("/var/lib/wroomd/messages.jsonl"));
    let (reference, total, number) = msg.part.unwrap_or((0, 0, 0));
    let line = format!(
        "{{\"slot\":{},\"sender\":{},\"time\":{},\"part\":[{reference},{total},{number}],\"text\":{}}}\n",
        json_string(&id.to_string()),
        json_string(&msg.sender),
        json_string(&msg.time),
        json_string(&msg.text)
    );
    if let Some(dir) = std::path::Path::new(&path).parent() {
        std::fs::create_dir_all(dir)?;
    }
    let mut file = std::fs::OpenOptions::new().create(true).append(true).open(&path)?;
    file.write_all(line.as_bytes())?;
    file.sync_data()?;
    info!("Stored a message on {id}");

    let slot_path = fmt_path(id);
    match conn.object_server().interface::<_, Slot>(slot_path.clone()).await {
        Ok(iface_ref) => {
            Slot::message_received(
                iface_ref.signal_context(),
                &msg.sender,
                &msg.text,
                &msg.time,
                msg.part.unwrap_or((0, 0, 0)),
            )
            .await?
        }
        Err(e) => info!("No slot at {slot_path} to announce a message on: {e}"),
    }
    Ok(())
}
