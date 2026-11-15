use super::qmux::{self, QmuxCmd};
use super::services::QmiService;
use super::{Client, QmiDevice};
use crate::context::{spawn_context, Event, ResultSender, StateContext};
use crate::devices::{Action, ActionError, DeviceHandle, DeviceID};
use futures::channel::{mpsc, oneshot};
use futures::future::BoxFuture;
use futures::stream::{AbortHandle, Abortable, StreamExt, TryStreamExt};
use log::{debug, error, trace, warn};
use qmi::{self, QmiEnum, QmiStruct};
use qrtr::{self, QrtrMessage, QrtrSocket};
use std::collections::{HashMap, HashSet};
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

async fn process_ctrl_packet(ctx: &QrtrBundle, msg: &QrtrMessage) -> Result<(), ActionError> {
    let pktype: CtrlPacketType = qmi::struct_from_bytes(&msg.data[..4])?;
    if matches!(pktype, CtrlPacketType::NewServer | CtrlPacketType::DelServer) {
        // The modem announces many services wroomd has no use for (and no name for).
        let service = msg.data.get(4..8).map(|b| u32::from_le_bytes([b[0], b[1], b[2], b[3]]));
        if let Some(service) = service {
            if qmi::struct_from_bytes::<QmiService>(&service.to_le_bytes()).is_err() {
                debug!("ignoring QRTR server for unknown service {service}");
                return Ok(());
            }
        }
        let server: QrtrServer = qmi::struct_from_bytes(&msg.data[4..])?;
        // Node 0 is assumed to be the modem
        if (server.instance >> 8) == 0 && server.node == 0 {
            if matches!(pktype, CtrlPacketType::DelServer) {
                let service = server.service;
                let removed = ctx.0.with(move |state| {
                    if state.ports.get(&service) != Some(&server.port) {
                        return false;
                    }
                    state.ports.remove(&service);
                    state.services.remove(&server.port);
                    state.initializing.remove(&service);
                    true
                }).await?;
                if removed && service == QmiService::WDS {
                    ctx.1.with(|state| state.reset_discovery()).await?;
                }
                return Ok(());
            }
            let action = Action::QmiInitService(server.service);
            ctx.0
                .with(move |state| {
                    state.ports.insert(server.service, server.port);
                    state.services.insert(server.port, server.service);
                })
                .await?;
            ctx.0.action(action).await
        } else {
            Ok(())
        }
    } else {
        Ok(())
    }
}

async fn process_message(
    ctx: QrtrBundle,
    dev: DeviceID,
    cid: Client,
    msg: &QrtrMessage,
) -> Result<(), ActionError> {
    if msg.port == QRTR_PORT_CTRL {
        process_ctrl_packet(&ctx, msg).await
    } else if msg.node == 0 {
        trace!("({:?}) Message: {:?}", cid, msg);
        let port = msg.port;
        let service = ctx
            .0
            .with(move |state| state.services.get(&port).copied())
            .await?;
        trace!("Message service: {:?}", service);
        match service {
            Some(service) => {
                super::common::process_msg(Box::new(ctx), dev, cid, service, &msg.data).await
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

fn spawn_socket(
    ctx: QrtrBundle,
    dev: DeviceID,
    cid: Client,
) -> io::Result<mpsc::UnboundedSender<QrtrCmd>> {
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
                            match process_message(ctx, dev, cid, &msg).await {
                                Ok(_) => (),
                                Err(ActionError::NotMapped) => (), // avoid log spam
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

pub struct QrtrDevice {
    id: DeviceID,
    /// The QMUX control port, for services without a QRTR server.
    qmux: Option<mpsc::UnboundedSender<QmuxCmd>>,
    senders: HashMap<Client, mpsc::UnboundedSender<QrtrCmd>>,
    ports: HashMap<QmiService, u32>,
    services: HashMap<u32, QmiService>,
    initializing: HashSet<QmiService>,
}

impl QrtrDevice {
    fn client(
        &mut self,
        ctx: &QrtrBundle,
        cid: Client,
    ) -> io::Result<mpsc::UnboundedSender<QrtrCmd>> {
        match self.senders.get(&cid) {
            Some(sender) => Ok(sender.clone()),
            None => {
                let sender = spawn_socket(ctx.clone(), self.id, cid)?;
                self.senders.insert(cid, sender.clone());
                Ok(sender)
            }
        }
    }

    fn init(&mut self, ctx: &QrtrBundle) -> Result<(), ActionError> {
        let msg = CtrlPacketType::NewLookup;
        self.client(ctx, Client::Subs(0))?
            .unbounded_send(QrtrCmd::Msg(QrtrMessage {
                node: 1,
                port: QRTR_PORT_CTRL,
                data: msg.to_bytes()?,
            }))
            .map_err(|e| ActionError::Other(format!("failed to send QRTR message: {e}")))
    }
}

/// Services used over QMUX when they have no QRTR server, in this order.
const QMUX_SERVICES: [QmiService; 5] = [
    QmiService::UIM,
    QmiService::NAS,
    QmiService::Voice,
    QmiService::WMS,
    QmiService::WDS,
];

/// How many times to initialize a QMUX service, 3 seconds apart, before giving up.
const QMUX_INIT_ATTEMPTS: u32 = 10;

/// Keep the QMUX port (WROOMD_QMUX_DEVICE, by default /dev/wwan0qmi0; empty to not use
/// one) open: it appears once a DPM client maps it and goes away with a modem restart.
fn spawn_qmux(ctx: QrtrBundle) {
    let path = std::env::var("WROOMD_QMUX_DEVICE").unwrap_or(String::from("/dev/wwan0qmi0"));
    if path.is_empty() {
        return;
    }
    let (msg_tx, mut msg_rx) = mpsc::unbounded::<qmux::QmuxMessage>();
    let ctx2 = ctx.clone();
    tokio::spawn(async move {
        while let Some(msg) = msg_rx.next().await {
            let ctx = ctx2.clone();
            tokio::spawn(async move {
                let dev = match ctx.0.with(|q| q.id).await {
                    Ok(dev) => dev,
                    Err(_) => return,
                };
                match super::common::process_msg(Box::new(ctx), dev, msg.client, msg.service, &msg.data)
                    .await
                {
                    Ok(_) | Err(ActionError::NotMapped) => (),
                    Err(e) => warn!("failed to process QMUX message: {e}"),
                }
            });
        }
    });
    tokio::spawn(async move {
        loop {
            if std::path::Path::new(&path).exists() {
                let ctx2 = ctx.clone();
                let ready = move |tx: mpsc::UnboundedSender<QmuxCmd>| {
                    tokio::spawn(async move {
                        if ctx2.0.with(move |q| q.qmux = Some(tx)).await.is_err() {
                            return;
                        }
                        // Right after kyf31-modem maps the port the modem may not
                        // answer yet: retry what failed for a while, as long as the
                        // port stays open.
                        let mut pending = QMUX_SERVICES.to_vec();
                        for attempt in 1..=QMUX_INIT_ATTEMPTS {
                            let mut failed = Vec::new();
                            for service in pending {
                                // QRTR servers can arrive while earlier QMUX services
                                // initialize. Their announcements already start init.
                                match ctx2.0.with(move |q| {
                                    q.qmux.is_some() && !q.ports.contains_key(&service)
                                }).await {
                                    Ok(true) => (),
                                    _ => continue,
                                }
                                if let Err(e) = ctx2.0.action(Action::QmiInitService(service)).await {
                                    if attempt == QMUX_INIT_ATTEMPTS {
                                        warn!("initializing {service:?} over QMUX failed: {e}");
                                    } else {
                                        debug!("initializing {service:?} over QMUX failed (attempt {attempt}): {e}");
                                    }
                                    failed.push(service);
                                }
                            }
                            pending = failed;
                            if pending.is_empty() || attempt == QMUX_INIT_ATTEMPTS {
                                break;
                            }
                            tokio::time::sleep(std::time::Duration::from_secs(3)).await;
                            if !matches!(ctx2.0.with(|q| q.qmux.is_some()).await, Ok(true)) {
                                break;
                            }
                        }
                    });
                };
                if let Err(e) = qmux::run(&path, ready, msg_tx.clone()).await {
                    warn!("QMUX port {path}: {e}");
                }
                let _ = ctx.0.with(|q| {
                    q.qmux = None;
                    q.initializing.clear();
                }).await;
                if let Ok(dev) = ctx.0.with(|q| q.id).await {
                    if let Err(e) = super::common::drop_data_calls(Box::new(ctx.clone()), dev).await {
                        warn!("ending data calls after losing QMUX failed: {e}");
                    }
                }
            }
            tokio::time::sleep(std::time::Duration::from_secs(3)).await;
        }
    });
}

#[derive(Clone)]
pub struct QrtrBundle(StateContext<QrtrDevice>, StateContext<super::State>);

impl QrtrBundle {
    pub fn new(
        id: DeviceID,
        action_sender: mpsc::UnboundedSender<(Action, Option<ResultSender>)>,
        dbus_sender: mpsc::UnboundedSender<Event>,
    ) -> Self {
        QrtrBundle(
            spawn_context(
                QrtrDevice {
                    id,
                    qmux: None,
                    senders: HashMap::new(),
                    ports: HashMap::new(),
                    services: HashMap::new(),
                    initializing: HashSet::new(),
                },
                action_sender.clone(),
                dbus_sender.clone(),
            ),
            spawn_context(super::State::default(), action_sender, dbus_sender),
        )
    }
}

impl QmiDevice for QrtrBundle {
    fn close(&self, cid: Client) -> BoxFuture<'_, ()> {
        Box::pin(async move {
            match self.0.with(move |q| q.senders.remove(&cid)).await {
                // A client that only talked over QMUX has no QRTR socket.
                Ok(None) => debug!("no QRTR socket to close for {cid:?}"),
                Ok(Some(tx)) => match tx.unbounded_send(QrtrCmd::Close) {
                    Ok(_) => (),
                    Err(e) => warn!("sending close message failed: {e}"),
                },
                Err(e) => warn!("getting sender to close client failed: {e}"),
            }
            if let Ok(Some(qmux)) = self.0.with(|q| q.qmux.clone()).await {
                let _ = qmux.unbounded_send(QmuxCmd::Close(cid));
            }
        })
    }

    fn send_msg(
        &self,
        cid: Client,
        service: QmiService,
        data: Vec<u8>,
    ) -> BoxFuture<'_, Result<(), ActionError>> {
        Box::pin(async move {
            let handle = self.clone();
            let (on_qrtr, qmux) = self
                .0
                .with(move |q| (q.ports.contains_key(&service), q.qmux.clone()))
                .await?;
            if !on_qrtr {
                let qmux = qmux.ok_or(ActionError::QmiServiceNotFound)?;
                let (done, result) = oneshot::channel();
                qmux.unbounded_send(QmuxCmd::Send {
                    client: cid,
                    service,
                    data,
                    done,
                })
                .map_err(|_| ActionError::QmiServiceNotFound)?;
                return result.await.map_err(|_| ActionError::QmiServiceNotFound)?;
            }
            self.0
                .with(move |q| {
                    let msg = match q.ports.get(&service) {
                        Some(port) => Ok(QrtrMessage {
                            node: 0,
                            port: *port,
                            data,
                        }),
                        None => Err(ActionError::QmiServiceNotFound),
                    }?;
                    q.client(&handle, cid)?
                        .unbounded_send(QrtrCmd::Msg(msg))
                        .map_err(|e| {
                            ActionError::Other(format!("failed to send QRTR message: {e}"))
                        })
                })
                .await?
        })
    }

    fn state(&self) -> &'_ StateContext<super::State> {
        &self.1
    }
}

impl DeviceHandle for QrtrBundle {
    fn action(self, act: Action) -> BoxFuture<'static, Result<(), ActionError>> {
        Box::pin(async move {
            match act {
                Action::QrtrInit => {
                    spawn_qmux(self.clone());
                    self.0.clone().with(move |q| q.init(&self)).await?
                }
                Action::QmiInitService(service) => {
                    // A QRTR announcement may race an already running QMUX init.
                    if !self.0.with(move |q| q.initializing.insert(service)).await? {
                        return Ok(());
                    }
                    let id = self.0.with(|q| q.id).await?;
                    let result = super::common::action(
                        Box::new(self.clone()), id, Action::QmiInitService(service),
                    ).await;
                    self.0.with(move |q| q.initializing.remove(&service)).await?;
                    result
                }
                _ => {
                    let id = self.0.with(|q| q.id).await?;
                    super::common::action(Box::new(self.clone()), id, act).await
                }
            }
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::devices::{DataNetworkID, SlotID};

    #[tokio::test(flavor = "current_thread")]
    async fn removed_wds_server_releases_discovery_without_removing_networks() {
        let (actions, _action_rx) = mpsc::unbounded();
        let (events, _event_rx) = mpsc::unbounded();
        let ctx = QrtrBundle::new(DeviceID::QRTR, actions, events);
        ctx.0.with(|state| {
            state.ports.insert(QmiService::WDS, 1);
            state.services.insert(1, QmiService::WDS);
            state.initializing.insert(QmiService::WDS);
        }).await.unwrap();
        ctx.1.with(|state| {
            state.profile_reads.insert(0);
            state.profile_recovery.insert(0);
            state.networks.insert(DataNetworkID {
                slot: SlotID { device: DeviceID::QRTR, slot: 0 },
                network: 1,
            });
        }).await.unwrap();
        let removed_server = |port| {
            let mut data = CtrlPacketType::DelServer.to_bytes().unwrap();
            data.extend(QrtrServer {
                service: QmiService::WDS, instance: 0, node: 0, port,
            }.to_bytes().unwrap());
            QrtrMessage { node: 0, port: QRTR_PORT_CTRL, data }
        };
        // A delayed deletion of an older server must leave its replacement alone.
        process_ctrl_packet(&ctx, &removed_server(2)).await.unwrap();
        assert!(ctx.0.with(|state| state.initializing.contains(&QmiService::WDS)).await.unwrap());
        process_ctrl_packet(&ctx, &removed_server(1)).await.unwrap();
        assert!(ctx.0.with(|state| {
            state.ports.is_empty() && state.services.is_empty() && state.initializing.is_empty()
        }).await.unwrap());
        assert!(ctx.1.with(|state| {
            state.profile_reads.is_empty() && state.profile_recovery.is_empty() && state.networks.len() == 1
        }).await.unwrap());
    }
}
