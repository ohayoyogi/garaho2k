use futures::future::BoxFuture;
use std::collections::HashMap;
use std::error::Error;
use std::fmt::{self, Display};

pub mod qmi_common;
mod qmi_modem;
pub mod qrtr;
pub mod util;

use qmi_common::QmiService;

#[derive(Debug, Hash, Clone, Eq, PartialEq)]
pub enum DeviceID {
    QRTR,
}

impl Display for DeviceID {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        match self {
            DeviceID::QRTR => f.write_str("qrtr"),
        }
    }
}

#[derive(Debug, Hash, Clone, Eq, PartialEq)]
pub struct SlotID {
    pub device: DeviceID,
    pub slot: u32,
}

impl Display for SlotID {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        write!(f, "{}/{}", self.device, self.slot)
    }
}

#[derive(Debug, Hash, Clone, Eq, PartialEq)]
pub struct CallID {
    pub slot: SlotID,
    pub call: u32,
}

impl Display for CallID {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        write!(f, "{}/call/{}", self.slot, self.call)
    }
}

#[derive(Debug, Clone, Eq, PartialEq)]
pub enum Lock {
    None,
    PIN,
    PUK,
    Personalization,
    Permanent,
}

impl Display for Lock {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        let s = match self {
            Lock::None => "none",
            Lock::PIN => "pin",
            Lock::PUK => "puk",
            Lock::Personalization => "personalization",
            Lock::Permanent => "permanent",
        };
        f.write_str(s)
    }
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub enum CodeKind {
    PIN1,
    PIN2,
    UPIN,
}

impl Display for CodeKind {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        let s = match self {
            CodeKind::PIN1 => "pin1",
            CodeKind::PIN2 => "pin2",
            CodeKind::UPIN => "upin",
        };
        f.write_str(s)
    }
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Code {
    pub kind: CodeKind,
    pub retries: u32,
    pub unblock_retries: u32,
    pub verified: bool,
}

#[derive(Clone, Debug)]
pub struct CardStatus {
    pub priority: u32,
    pub lock: Lock,
    pub codes: Vec<Code>,
}

#[derive(Clone, Debug, Default, Eq, PartialEq)]
pub enum NetworkState {
    #[default]
    Unavailable,
    Searching,
    Denied,
    Registered,
}

impl Display for NetworkState {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        let s = match self {
            NetworkState::Unavailable => "unavailable",
            NetworkState::Searching => "searching",
            NetworkState::Denied => "denied",
            NetworkState::Registered => "registered",
        };
        f.write_str(s)
    }
}

#[derive(Clone, Debug, Default)]
pub struct NetworkStatus {
    pub signal: u32,
    pub state: NetworkState,
    pub operator: String,
    pub roaming: bool,
}

#[derive(Clone, Debug, Default)]
pub struct SlotStatus {
    pub card: Option<CardStatus>,
    pub network: NetworkStatus,
}

#[derive(Clone, Debug, Default, Eq, PartialEq)]
pub enum Direction {
    #[default]
    Unknown,
    Outgoing,
    Incoming,
}

impl Display for Direction {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        let s = match self {
            Direction::Unknown => "unknown",
            Direction::Outgoing => "outgoing",
            Direction::Incoming => "incoming",
        };
        f.write_str(s)
    }
}

#[derive(Clone, Debug, Default, Eq, PartialEq)]
pub enum CallState {
    #[default]
    Unknown,
    Initializing,
    Ringing,
    Active,
    Hold,
    Waiting,
    Ending,
}

impl Display for CallState {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        let s = match self {
            CallState::Unknown => "unknown",
            CallState::Initializing => "initializing",
            CallState::Ringing => "ringing",
            CallState::Active => "active",
            CallState::Hold => "hold",
            CallState::Waiting => "waiting",
            CallState::Ending => "ending",
        };
        f.write_str(s)
    }
}

#[derive(Clone, Debug, Default)]
pub struct CallStatus {
    pub number: String,
    pub direction: Direction,
    pub state: CallState,
}

#[derive(Debug)]
pub enum Action {
    QrtrInit,
    QmiInitService(QmiService),
    QmiReloadCardStatus,
    ActivateCard(SlotID),
    DeactivateCard(SlotID),
    UnlockCard {
        slot: SlotID,
        code_kind: CodeKind,
        code: String,
    },
    UnblockCard {
        slot: SlotID,
        code_kind: CodeKind,
        puk: String,
        new_code: String,
    },
    Dial {
        slot: SlotID,
        number: String,
    },
    Accept(CallID),
    Hangup(CallID),
}

#[derive(Debug)]
pub enum ActionError {
    Other(String),
    Qmi(qmi::Error),
    QmiServiceNotFound,
    NoSlotSubscription,
}

impl From<std::io::Error> for ActionError {
    fn from(e: std::io::Error) -> Self {
        ActionError::Other(e.to_string())
    }
}

impl From<zbus::Error> for ActionError {
    fn from(e: zbus::Error) -> Self {
        ActionError::Other(e.to_string())
    }
}

impl From<qmi::Error> for ActionError {
    fn from(e: qmi::Error) -> Self {
        ActionError::Qmi(e)
    }
}

impl Display for ActionError {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        match self {
            ActionError::Other(msg) => f.write_str(msg),
            ActionError::Qmi(err) => write!(f, "QMI error: {err}"),
            ActionError::QmiServiceNotFound => f.write_str("QMI service not found"),
            ActionError::NoSlotSubscription => {
                f.write_str("slot <-> subscription mapping not found")
            }
        }
    }
}

impl Error for ActionError {}

pub trait DeviceHandle {
    fn action(&self, act: Action) -> BoxFuture<'_, Result<(), ActionError>>;
}

#[derive(Default)]
pub struct State {
    aids: HashMap<u32, Vec<u8>>,
    qmi_session_slots: Vec<Option<u32>>,
    qmi_slot_sessions: Vec<Option<u32>>,
    qrtr_ports: HashMap<QmiService, u32>,
    qrtr_services: HashMap<u32, QmiService>,
    qmi_txn_id: std::num::Wrapping<u16>,
}
