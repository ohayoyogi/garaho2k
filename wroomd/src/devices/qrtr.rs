use super::qmi_common::QmiService;
use super::qmi_modem::{self, Client, QmiDevice};
use super::{Action, ActionError, DeviceHandle, DeviceID};
use crate::context::StateContext;
use futures::channel::mpsc;
use futures::future::BoxFuture;
use futures::stream::{AbortHandle, Abortable, StreamExt, TryStreamExt};
use log::{debug, error, trace, warn};
use qmi::{self, QmiEnum, QmiStruct};
use qrtr::{self, QrtrMessage, QrtrSocket};
use std::collections::HashMap;
use std::io;

const QRTR_PORT_CTRL: u32 = 0xfffffffe;

#[derive(Clone)]
pub struct QrtrDevice {
    ctx: StateContext,
    senders: HashMap<Client, mpsc::UnboundedSender<QrtrCmd>>,
}

pub struct State {
    pub handle: QrtrDevice,
    ports: HashMap<QmiService, u32>,
    services: HashMap<u32, QmiService>,
}

impl State {
    pub fn new(handle: QrtrDevice) -> Self {
        State {
            handle,
            ports: HashMap::new(),
            services: HashMap::new(),
        }
    }
}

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

async fn process_ctrl_packet(ctx: &StateContext, msg: &QrtrMessage) -> Result<(), ActionError> {
    let pktype: CtrlPacketType = qmi::struct_from_bytes(&msg.data[..4])?;
    if matches!(pktype, CtrlPacketType::NewServer) {
        let server: QrtrServer = qmi::struct_from_bytes(&msg.data[4..])?;
        // Node 0 is assumed to be the modem
        if (server.instance >> 8) == 0 && server.node == 0 {
            let action = Action::QmiInitService(server.service);
            ctx.with(move |mut state| {
                state.qrtr.ports.insert(server.service, server.port);
                state.qrtr.services.insert(server.port, server.service);
                (state, ())
            })
            .await?;
            ctx.action(action).await
        } else {
            Ok(())
        }
    } else {
        Ok(())
    }
}

async fn process_message(
    ctx: &StateContext,
    cid: Client,
    msg: &QrtrMessage,
) -> Result<(), ActionError> {
    if msg.port == QRTR_PORT_CTRL {
        process_ctrl_packet(ctx, msg).await
    } else if msg.node == 0 {
        trace!("({:?}) Message: {:?}", cid, msg);
        let port = msg.port;
        let service = ctx
            .with(move |state| {
                let service = state.qrtr.services.get(&port).copied();
                (state, service)
            })
            .await?;
        trace!("Message service: {:?}", service);
        match service {
            Some(service) => {
                qmi_modem::process_msg(ctx, DeviceID::QRTR, cid, service, &msg.data).await
            }
            None => Ok(()),
        }
    } else {
        Ok(())
    }
}

enum QrtrCmd {
    Msg(QrtrMessage),
    Close,
}

enum QrtrErr {
    Fail(io::Error),
    Close,
}

fn spawn_socket(ctx: StateContext, cid: Client) -> io::Result<mpsc::UnboundedSender<QrtrCmd>> {
    debug!("Opening QRTR {:?} socket", cid);
    let socket = std::sync::Arc::new(QrtrSocket::new()?);
    let socket2 = socket.clone();
    let (abort_handle, abort_reg) = AbortHandle::new_pair();
    let (sender, receiver) = mpsc::unbounded();
    tokio::spawn(async move {
        let result = receiver
            .map(Ok)
            .try_for_each(|cmd| async {
                match cmd {
                    QrtrCmd::Msg(msg) => match socket.write(msg).await {
                        Ok(_) => Ok(()),
                        Err(e) => Err(QrtrErr::Fail(e)),
                    },
                    QrtrCmd::Close => Err(QrtrErr::Close),
                }
            })
            .await;
        match result {
            Ok(_) => error!("unexpected end of stream"),
            Err(QrtrErr::Fail(e)) => error!("failed to send QRTR message: {e}"),
            Err(QrtrErr::Close) => abort_handle.abort(),
        }
    });
    tokio::spawn(async move {
        let stream = Abortable::new(socket2.stream(), abort_reg);
        stream
            .for_each(|result| async {
                match result {
                    Ok(msg) => {
                        let ctx = ctx.clone();
                        tokio::spawn(async move {
                            match process_message(&ctx, cid, &msg).await {
                                Ok(_) => (),
                                Err(e) => warn!("failed to process QRTR message: {e}"),
                            }
                        });
                    }
                    Err(e) => error!("failed to receive QRTR message: {e}"),
                }
            })
            .await;
        debug!("Closed QRTR {:?} socket", cid);
    });
    Ok(sender)
}

impl QrtrDevice {
    pub fn new(ctx: StateContext) -> io::Result<Self> {
        let mut dev = QrtrDevice {
            ctx,
            senders: HashMap::new(),
        };
        dev.alloc_client(Client::Subs(0))?;
        dev.alloc_client(Client::Subs(1))?;
        dev.alloc_client(Client::Subs(2))?;
        Ok(dev)
    }

    async fn qrtr_init(&self) -> Result<(), ActionError> {
        let msg = CtrlPacketType::NewLookup;
        self.senders
            .get(&Client::Subs(0))
            .expect("no primary client")
            .unbounded_send(QrtrCmd::Msg(QrtrMessage {
                node: 1,
                port: QRTR_PORT_CTRL,
                data: msg.to_bytes()?,
            }))
            .map_err(|e| ActionError::Other(format!("failed to send QRTR message: {e}")))
    }
}

impl QmiDevice for QrtrDevice {
    fn alloc_client(&mut self, cid: Client) -> io::Result<()> {
        if self.senders.get(&cid).is_none() {
            let sender = spawn_socket(self.ctx.clone(), cid)?;
            self.senders.insert(cid, sender);
        }
        Ok(())
    }

    fn close(&self, cid: Client) -> BoxFuture<'_, ()> {
        Box::pin(async move {
            match self.senders.get(&cid) {
                None => warn!("closing nonexistent client"),
                Some(tx) => match tx.unbounded_send(QrtrCmd::Close) {
                    Ok(_) => (),
                    Err(e) => warn!("sending close message failed: {e}"),
                },
            }
        })
    }

    fn send_msg<'a>(
        &'a self,
        ctx: &'a StateContext,
        cid: Client,
        service: QmiService,
        data: Vec<u8>,
    ) -> BoxFuture<'a, Result<(), ActionError>> {
        Box::pin(async move {
            let port = ctx
                .with(move |state| {
                    let port = state.qrtr.ports.get(&service).copied();
                    (state, port)
                })
                .await?;
            let msg = match port {
                Some(port) => Ok(QrtrMessage {
                    node: 0,
                    port,
                    data,
                }),
                None => Err(ActionError::QmiServiceNotFound),
            }?;
            self.senders
                .get(&cid)
                .ok_or(ActionError::NotMapped)?
                .unbounded_send(QrtrCmd::Msg(msg))
                .map_err(|e| ActionError::Other(format!("failed to send QRTR message: {e}")))
        })
    }
}

impl DeviceHandle for QrtrDevice {
    fn action(&self, act: Action) -> BoxFuture<'_, Result<(), ActionError>> {
        Box::pin(async move {
            match act {
                Action::QrtrInit => self.qrtr_init().await,
                _ => qmi_modem::action(self, &self.ctx, act).await,
            }
        })
    }
}
