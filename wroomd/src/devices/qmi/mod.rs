use crate::context::StateContext;
use crate::devices::{ActionError, DataNetworkID, DeviceHandle};
use futures::future::BoxFuture;
use std::collections::{HashMap, HashSet};

mod common;
mod qmux;
pub mod qrtr;
pub mod services;

use services::QmiService;

#[derive(Clone, Copy, Debug, Eq, Hash, PartialEq)]
pub enum Client {
    Subs(u8),
    Net(u8, u8),
    Net6(u8, u8),
}

#[derive(Default)]
struct State {
    aids: HashMap<u8, Vec<u8>>,
    ports: HashMap<(u8, u8), u8>,
    last_used_port: u8,
    /// APN of each (subscription, profile), as the modem reports it.
    apns: HashMap<(u8, u8), String>,
    /// Network clients that asked for a data call and have not seen it end. Every WDS
    /// client hears the packet service status of the data call, not only the one that
    /// started it.
    started: HashSet<Client>,
    /// Published networks survive service reinitialization, just like their D-Bus objects.
    networks: HashSet<DataNetworkID>,
    profile_reads: HashSet<u8>,
    profile_recovery: HashSet<u8>,
    power_save: HashMap<u8, bool>,
    nas_power_lock: std::sync::Arc<tokio::sync::Mutex<()>>,
    session_slots: Vec<Option<u8>>,
    slot_sessions: Vec<Option<u8>>,
    txn_id: std::num::Wrapping<u16>,
}

impl State {
    fn reset_discovery(&mut self) {
        self.profile_reads.clear();
        self.profile_recovery.clear();
    }

    fn needs_networks(&self, subs: u8) -> bool {
        match self.session_slots.get(subs as usize).copied().flatten() {
            Some(slot) => !self.networks.iter().any(|net| net.slot.slot == slot),
            None => false,
        }
    }
}

trait QmiDevice: DeviceHandle {
    fn close(&self, cid: Client) -> BoxFuture<'_, ()>;
    fn send_msg(
        &self,
        cid: Client,
        service: QmiService,
        data: Vec<u8>,
    ) -> BoxFuture<'_, Result<(), ActionError>>;
    fn state(&self) -> &'_ StateContext<State>;
}
