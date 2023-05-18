use crate::state::Lookup;
use futures::sink::{self, Sink, SinkExt};
use futures::stream::{self, Stream};
use std::error::Error;
use std::fmt::{self, Display};
use std::pin::Pin;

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
    pub slot: usize,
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
    pub lock: Lock,
    pub codes: Vec<Code>,
}

#[derive(Clone, Debug, Default)]
pub struct SlotStatus {
    pub card: Option<CardStatus>,
}

#[derive(Debug)]
pub enum Action {
    QmiReloadCardStatus,
    QrtrInit,
    QrtrInitService {
        service: QmiService,
        port: u32,
    },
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
    TooManyActions,
}

#[derive(Debug)]
pub struct Txn(pub u8, pub Action);

impl ActionError {
    fn from_error(err: impl Error) -> Self {
        ActionError::Other(err.to_string())
    }
    fn from_qmi(err: qmi::Error) -> Self {
        ActionError::Qmi(err)
    }
}

impl Display for ActionError {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        match self {
            ActionError::Other(msg) => f.write_str(msg),
            ActionError::Qmi(err) => write!(f, "QMI error: {err}"),
            ActionError::QmiServiceNotFound => f.write_str("QMI service not found"),
            ActionError::TooManyActions => f.write_str("too many simultaneous actions"),
        }
    }
}

impl Error for ActionError {}

pub type ActionResult = Result<(), ActionError>;

pub enum Event {
    Action(
        Action,
        Option<futures::channel::oneshot::Sender<ActionResult>>,
    ),
    ActionComplete(u8, ActionResult),
    StateLookup(Box<dyn Lookup + Send>),
    DeviceError(DeviceID, String),
    QrtrUpdateLookup {
        service: QmiService,
        port: u32,
    },
    UpdateSlot(SlotID, Box<dyn FnOnce(&SlotStatus) -> SlotStatus + Send>),
}

trait MapErrorEvent {
    type Inner;
    fn map_error_event(self, dev: DeviceID) -> Self::Inner;
}

impl<T> MapErrorEvent for Result<Vec<Event>, T>
where
    T: Error,
{
    type Inner = Vec<Event>;
    fn map_error_event(self, dev: DeviceID) -> Vec<Event> {
        match self {
            Ok(events) => events,
            Err(err) => vec![Event::DeviceError(dev, err.to_string())],
        }
    }
}

pub struct Channel<'a> {
    pub inp: Pin<Box<dyn Sink<Txn, Error = ActionError> + 'a>>,
    pub out: Pin<Box<dyn Stream<Item = Event> + 'a>>,
}

impl Channel<'_> {
    pub fn once(ev: Event) -> Self {
        Channel {
            inp: Box::pin(sink::drain().sink_map_err(|_| -> ActionError {
                // This closure is never called and only needed
                // for its return type
                panic!("unreachable")
            })),
            out: Box::pin(stream::iter([ev])),
        }
    }
}
