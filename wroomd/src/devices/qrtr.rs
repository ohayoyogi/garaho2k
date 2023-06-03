use super::qmi_common::QmiService;
use super::qmi_modem::{self, QmiDevice};
use super::{Action, ActionError, DeviceHandle, DeviceID};
use crate::context::StateContext;
use futures::channel::mpsc;
use futures::future::BoxFuture;
use futures::stream::StreamExt;
use log::{error, trace};
use qmi::{self, QmiEnum, QmiStruct};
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

async fn process_ctrl_packet(ctx: &StateContext, msg: &QrtrMessage) -> Result<(), ActionError> {
    let pktype: CtrlPacketType = qmi::struct_from_bytes(&msg.data[..4])?;
    if matches!(pktype, CtrlPacketType::NewServer) {
        let server: QrtrServer = qmi::struct_from_bytes(&msg.data[4..])?;
        // Node 0 is assumed to be the modem
        if (server.instance >> 8) == 0 && server.node == 0 {
            let action = Action::QmiInitService(server.service);
            ctx.with(move |mut state| {
                state.qrtr_ports.insert(server.service, server.port);
                state.qrtr_services.insert(server.port, server.service);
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

async fn process_message(ctx: &StateContext, msg: &QrtrMessage) -> Result<(), ActionError> {
    if msg.port == QRTR_PORT_CTRL {
        process_ctrl_packet(ctx, msg).await
    } else if msg.node == 0 {
        trace!("Message: {:#?}", msg);
        let port = msg.port;
        let service = ctx
            .with(move |state| {
                let service = state.qrtr_services.get(&port).cloned();
                (state, service)
            })
            .await?;
        trace!("Message service: {:#?}", service);
        match service {
            Some(service) => qmi_modem::process_msg(ctx, DeviceID::QRTR, service, &msg.data).await,
            None => Ok(()),
        }
    } else {
        Ok(())
    }
}

#[derive(Clone)]
pub struct QrtrDevice {
    ctx: StateContext,
    sender: mpsc::UnboundedSender<QrtrMessage>,
}

impl QrtrDevice {
    pub fn new(ctx: StateContext) -> io::Result<Self> {
        let socket = std::sync::Arc::new(QrtrSocket::new()?);
        let socket2 = socket.clone();
        let ctx2 = ctx.clone();
        let (sender, receiver) = mpsc::unbounded();
        tokio::spawn(async move {
            receiver
                .for_each(|msg| async {
                    match socket.write(msg).await {
                        Ok(_) => (),
                        Err(e) => error!("failed to send QRTR message: {e}"),
                    }
                })
                .await;
        });
        tokio::spawn(async move {
            socket2
                .stream()
                .for_each(|result| async {
                    match result {
                        Ok(msg) => {
                            let ctx = ctx2.clone();
                            tokio::spawn(async move {
                                match process_message(&ctx, &msg).await {
                                    Ok(_) => (),
                                    Err(e) => error!("failed to process QRTR message: {e}"),
                                }
                            });
                        }
                        Err(e) => error!("failed to receive QRTR message: {e}"),
                    }
                })
                .await;
        });
        Ok(QrtrDevice { ctx, sender })
    }

    async fn qrtr_init(&self) -> Result<(), ActionError> {
        let msg = CtrlPacketType::NewLookup;
        self.sender
            .unbounded_send(QrtrMessage {
                node: 1,
                port: QRTR_PORT_CTRL,
                data: msg.to_bytes().map_err(ActionError::from_error)?,
            })
            .map_err(|e| ActionError::Other(format!("failed to send QRTR message: {e}")))
    }
}

impl QmiDevice for QrtrDevice {
    fn send_msg<'a>(
        &'a self,
        ctx: &'a StateContext,
        service: QmiService,
        data: Vec<u8>,
    ) -> BoxFuture<'a, Result<(), ActionError>> {
        Box::pin(async move {
            let port = ctx
                .with(move |state| {
                    let port = state.qrtr_ports.get(&service).cloned();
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
            self.sender
                .unbounded_send(msg)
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
