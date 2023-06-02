use futures::future::BoxFuture;
use std::collections::HashMap;
use std::error::Error;
use std::fmt::{self, Display};

pub mod qmi_common;
mod qmi_modem;
pub mod qrtr;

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

#[derive(Clone, Debug, Default)]
pub struct SlotStatus {
    pub card: Option<CardStatus>,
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
}

#[derive(Debug)]
pub enum ActionError {
    Other(String),
    Qmi(qmi::Error),
    QmiServiceNotFound,
}

impl ActionError {
    pub fn from_error(err: impl Error) -> Self {
        ActionError::Other(err.to_string())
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
        }
    }
}

impl Error for ActionError {}

pub trait DeviceHandle {
    fn action<'a>(&'a self, act: Action) -> BoxFuture<'a, Result<(), ActionError>>;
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
