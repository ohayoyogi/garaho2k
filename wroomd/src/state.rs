use crate::dbus;
use crate::devices::{
    self, qmi_common::QmiService, Action, ActionError, ActionResult, DeviceID, Event, Txn,
};
use futures::channel::{mpsc, oneshot};
use futures::stream::{self, StreamExt};
use log::{debug, error, warn};
use std::collections::HashMap;
use zbus::Connection;

#[derive(Default)]
pub struct State {
    pub qrtr_ports: HashMap<QmiService, u32>,
    pub qrtr_services: HashMap<u32, QmiService>,
}

pub trait Lookup {
    fn respond(self: Box<Self>, i: &State) -> bool;
}

pub struct StateLookup<T, F>
where
    F: Fn(&State) -> T,
{
    sender: oneshot::Sender<T>,
    handler: F,
}

impl<T, F> Lookup for StateLookup<T, F>
where
    F: Fn(&State) -> T,
{
    fn respond(self: Box<Self>, i: &State) -> bool {
        self.sender.send((self.handler)(i)).is_ok()
    }
}

#[derive(Clone)]
pub struct StateContext {
    sender: mpsc::UnboundedSender<Event>,
}

impl StateContext {
    pub async fn action(&self, action: Action) -> ActionResult {
        let (tx, rx) = oneshot::channel::<ActionResult>();
        let result = self
            .sender
            .clone()
            .unbounded_send(Event::Action(action, Some(tx)));
        match result {
            Ok(_) => match rx.await {
                Ok(r) => r,
                Err(e) => Err(ActionError::Other(format!(
                    "waiting for action failed: {e}"
                ))),
            },
            Err(e) => Err(ActionError::Other(format!("failed to send action: {e}"))),
        }
    }
    /// This async function will never complete if waiting for it
    /// blocks the state's event loop
    pub async fn with<T>(
        &self,
        handler: impl Fn(&State) -> T + Send + 'static,
    ) -> Result<T, ActionError>
    where
        T: Send + 'static,
    {
        let (tx, rx) = oneshot::channel::<T>();
        let result = self
            .sender
            .clone()
            .unbounded_send(Event::StateLookup(Box::new(StateLookup {
                sender: tx,
                handler,
            })));
        match result {
            Ok(_) => rx
                .await
                .map_err(|e| ActionError::Other(format!("state lookup returned error: {e}"))),
            Err(e) => Err(ActionError::Other(format!(
                "failed to send state handler: {e}"
            ))),
        }
    }
}

fn qrtr_action(
    next_txn_id: &mut u8,
    txns: &mut HashMap<u8, Option<oneshot::Sender<ActionResult>>>,
    qrtr_tx: &mpsc::UnboundedSender<Txn>,
    a: Action,
    sender: Option<oneshot::Sender<ActionResult>>,
) {
    if devices::qrtr::will_complete(&a) {
        // 0 is reserved as a dummy ID
        if *next_txn_id == 255 {
            *next_txn_id = 1
        } else {
            *next_txn_id += 1;
        }
        match txns.get(next_txn_id) {
            None => {
                debug!("started action {}: {:#?}", *next_txn_id, a);
                txns.insert(*next_txn_id, sender);
                match qrtr_tx.unbounded_send(Txn(*next_txn_id, a)) {
                    Ok(_) => (),
                    Err(_) => error!("action forwarder gone"),
                }
            }
            Some(_) => {
                warn!("action {} has not finished yet!", *next_txn_id);
                if let Some(tx) = sender {
                    match tx.send(Err(ActionError::TooManyActions)) {
                        Ok(_) => (),
                        Err(_) => error!("action completion handler gone"),
                    }
                }
            }
        }
    } else {
        debug!("sending immediate action: {:#?}", a);
        match qrtr_tx.unbounded_send(Txn(0, a)) {
            Ok(_) => (),
            Err(_) => error!("action forwarder gone"),
        }
        if let Some(tx) = sender {
            match tx.send(Ok(())) {
                Ok(_) => (),
                Err(_) => error!("action completion handler gone"),
            }
        }
    }
}

pub async fn track_state(conn: Connection) {
    let mut state = State::default();
    let (ctx_tx, ctx_rx) = mpsc::unbounded::<Event>();
    let ctx = StateContext { sender: ctx_tx };

    // There is only one QRTR device. TODO: implement more device types
    let qrtr_dev = devices::qrtr::QrtrDevice::new().expect("failed to create qrtr device");
    let qrtr = qrtr_dev.monitor(&ctx);

    let init_stream = stream::iter(vec![Event::Action(Action::QrtrInit, None)]);
    let event_stream = stream::select(qrtr.out, ctx_rx);

    // We cannot do qrtr.inp.send(...).await from the event loop's body
    // because that will block ctx.with() calls. Instead, we need to
    // buffer actions in an unbounded channel and keep polling another
    // stream that forwards the actions to qrtr.inp. This way, any call
    // to ctx.with() will immediately trigger an event, after which the
    // streams will be polled again.

    let (qrtr_tx, qrtr_rx) = mpsc::unbounded::<Txn>();
    let qrtr_forwarder = stream::once(qrtr_rx.map(Ok).forward(qrtr.inp)).map(|res| {
        Event::DeviceError(
            DeviceID::QRTR,
            match res {
                Ok(_) => String::from("action stream terminated"),
                Err(e) => format!("fatal: {e}"),
            },
        )
    });

    let mut stream = stream::select(init_stream.chain(event_stream), qrtr_forwarder);

    let mut next_txn_id = 255u8;
    let mut txns = HashMap::<u8, Option<oneshot::Sender<ActionResult>>>::new();

    while let Some(event) = stream.next().await {
        match event {
            Event::Action(a, sender) => {
                qrtr_action(&mut next_txn_id, &mut txns, &qrtr_tx, a, sender);
            }
            Event::ActionComplete(id, result) => {
                if id == 0 {
                    debug!("got dummy complete event");
                } else {
                    match txns.remove(&id) {
                        Some(sender) => {
                            debug!("action {id} completed");
                            if let Some(tx) = sender {
                                match tx.send(result) {
                                    Ok(_) => (),
                                    Err(_) => error!("action completion handler gone"),
                                }
                            }
                        }
                        None => error!("got complete for unknown action {id}"),
                    }
                }
            }
            Event::StateLookup(sl) => {
                if !sl.respond(&state) {
                    error!("state lookup receiver gone")
                }
            }
            Event::DeviceError(id, e) => {
                error!("{:#?}: {e}", id)
            }
            Event::QrtrUpdateLookup { service, port } => {
                state.qrtr_services.insert(port, service);
                state.qrtr_ports.insert(service, port);
            }
            Event::UpdateSlot(id, update) => {
                match dbus::update_slot(&conn, &ctx, &id, update).await {
                    Ok(_) => (),
                    Err(e) => error!("dbus slot update error: {e}"),
                }
            }
        }
    }
}
