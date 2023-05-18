use super::qmi_common::QmiService;
use super::qmi_modem;
use super::{Action, ActionError, Channel, DeviceID, Event, MapErrorEvent, Txn};
use crate::state::{State, StateContext};
use futures::sink::SinkExt;
use futures::stream::{self, StreamExt};
use log::trace;
use qmi::{self, QmiEnum, QmiMessage, QmiStruct};
use qrtr::{self, QrtrMessage, QrtrSocket};
use std::io;

const QRTR_PORT_CTRL: u32 = 0xfffffffe;

#[derive(Debug, QmiEnum)]
#[repr(u32)]
enum CtrlPacketType {
    Data = 1,
    Hello = 2,
    Bye = 3,
    NewServer = 4,
    DelServer = 5,
    DelClient = 6,
    ResumeTx = 7,
    Exit = 8,
    Ping = 9,
    NewLookup = 10,
    DelLookup = 11,
}

#[derive(Debug, QmiStruct)]
struct QrtrServer {
    service: QmiService,
    instance: u32,
    node: u32,
    port: u32,
}

fn process_ctrl_packet(msg: &QrtrMessage) -> Result<Vec<Event>, qmi::Error> {
    let pktype: CtrlPacketType = qmi::struct_from_bytes(&msg.data[..4])?;
    match pktype {
        CtrlPacketType::NewServer => {
            let server: QrtrServer = qmi::struct_from_bytes(&msg.data[4..])?;
            // Node 0 is assumed to be the modem
            if (server.instance >> 8) == 0 && server.node == 0 {
                Ok(vec![
                    Event::QrtrUpdateLookup {
                        service: server.service,
                        port: server.port,
                    },
                    Event::Action(
                        Action::QrtrInitService {
                            service: server.service,
                            port: server.port,
                        },
                        None,
                    ),
                ])
            } else {
                Ok(vec![])
            }
        }
        _ => Ok(vec![]),
    }
}

fn process_message(state: &State, msg: &QrtrMessage) -> Vec<Event> {
    if msg.port == QRTR_PORT_CTRL {
        process_ctrl_packet(msg).map_error_event(DeviceID::QRTR)
    } else if msg.node == 0 {
        trace!("Message: {:#?}", msg);
        state
            .qrtr_services
            .get(&msg.port)
            .into_iter()
            .flat_map(|service| {
                qmi_modem::process_msg(DeviceID::QRTR, *service, &msg.data)
                    .map_error_event(DeviceID::QRTR)
            })
            .collect()
    } else {
        vec![]
    }
}

fn process_action(state: &State, act: &Txn) -> Result<Vec<QrtrMessage>, ActionError> {
    let res = match act {
        Txn(_id, Action::QrtrInit) => {
            let msg = CtrlPacketType::NewLookup;
            vec![QrtrMessage {
                node: 1,
                port: QRTR_PORT_CTRL,
                data: msg.to_bytes().map_err(ActionError::from_error)?,
            }]
        }
        Txn(_id, Action::QrtrInitService { service, port }) => match service {
            QmiService::UIM => qmi_modem::init_uim()
                .iter()
                .map(|msg| match msg.to_bytes(1) {
                    Ok(data) => Ok(QrtrMessage {
                        node: 0,
                        port: *port,
                        data,
                    }),
                    Err(err) => Err(ActionError::from_error(err)),
                })
                .collect::<Result<Vec<_>, _>>()?,
            _ => vec![],
        },
        qmi_act => qmi_modem::process_action(qmi_act)
            .map_err(ActionError::from_error)?
            .iter()
            .map(|(service, data)| match state.qrtr_ports.get(service) {
                Some(port) => Ok(QrtrMessage {
                    node: 0,
                    port: *port,
                    data: data.to_vec(),
                }),
                None => Err(ActionError::QmiServiceNotFound),
            })
            .collect::<Result<Vec<_>, _>>()?,
    };
    trace!("Action produced: {:#?}", res);
    Ok(res)
}

fn monitor_single<'a>(socket: &'a QrtrSocket, ctx: &'a StateContext) -> Channel<'a> {
    let inp = socket
        .sink()
        .sink_map_err(ActionError::from_error)
        .with_flat_map(|msgs: Vec<QrtrMessage>| stream::iter(msgs.into_iter().map(Ok)))
        .with(|action| async {
            ctx.with(Box::new(move |state: &State| {
                process_action(state, &action)
            }))
            .await
            .and_then(|result| result)
        });
    let out = socket
        .stream()
        .then(|result| async {
            match result {
                Ok(msg) => ctx
                    .with(Box::new(move |state: &State| process_message(state, &msg)))
                    .await
                    .map_error_event(DeviceID::QRTR),
                Err(err) => vec![Event::DeviceError(DeviceID::QRTR, err.to_string())],
            }
        })
        .flat_map(stream::iter);
    Channel {
        inp: Box::pin(inp),
        out: Box::pin(out),
    }
}

pub struct QrtrDevice {
    socket: QrtrSocket,
}

impl QrtrDevice {
    pub fn monitor<'a>(&'a self, ctx: &'a StateContext) -> Channel<'a> {
        monitor_single(&self.socket, ctx)
    }
    pub fn new() -> io::Result<Self> {
        Ok(QrtrDevice {
            socket: QrtrSocket::new()?,
        })
    }
}

// Hopefully, this will no longer be needed someday
pub fn will_complete(act: &Action) -> bool {
    match act {
        Action::QrtrInit => false,
        Action::QrtrInitService { service, .. } => matches!(service, QmiService::UIM),
        _ => true,
    }
}
