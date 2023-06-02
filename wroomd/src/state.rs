use crate::context::StateContext;
use crate::dbus;
use crate::devices::{self, Action, ActionError, DeviceHandle, State};
use crate::event::{Event, ResultSender, Visitor};
use futures::stream::{self, StreamExt};
use log::{debug, error};
use std::collections::HashMap;
use zbus::Connection;

fn action(
    handle: impl DeviceHandle + Send + 'static,
    a: Action,
    sender: Option<ResultSender>,
) {
    debug!("starting action {:#?}", a);
    tokio::spawn(async move {
        let pending_action = handle.action(a);
        let result = pending_action.await;
        debug!("action completed");
        if let Some(tx) = sender {
            match tx.send(result) {
                Ok(_) => (),
                Err(_) => error!("action completion handler gone"),
            }
        }
    });
}

pub async fn track_state(conn: Connection) {
    let mut state = State::default();
    let (ctx, ctx_rx) = StateContext::new();

    let init_stream = stream::iter(vec![Event::Action(Action::QrtrInit, None)]);
    let mut stream = Box::pin(init_stream.chain(ctx_rx));

    let mut handlers = HashMap::<u32, ResultSender>::new();

    // There is only one QRTR device. TODO: implement more device types
    let qrtr = devices::qrtr::QrtrDevice::new(ctx.clone())
        .expect("failed to create qrtr device");

    while let Some(event) = stream.next().await {
        match event {
            Event::Action(a, sender) => {
                action(qrtr.clone(), a, sender);
            }
            Event::Wait(token, tx) => {
                debug!("waiting for {token}");
                handlers.insert(token, tx);
            }
            Event::Complete(token, result) => {
                match handlers.remove(&token) {
                    Some(tx) => {
                        debug!("{token} completed");
                        match tx.send(result) {
                            Ok(_) => (),
                            Err(_) => error!("completion handler gone"),
                        }
                    }
                    None => error!("got unexpected completion {token}"),
                }
            }
            Event::StateUpdate(visitor) => {
                let (new_state, ok) = visitor.visit(state);
                state = new_state;
                if !ok {
                    error!("state handler disconnected");
                }
            }
            Event::UpdateSlot(id, update, tx) => {
                let r = match dbus::update_slot(&conn, &ctx, &id, update).await {
                    Ok(_) => Ok(()),
                    Err(e) => Err(ActionError::from_error(e)),
                };
                match tx.send(r) {
                    Ok(_) => (),
                    Err(_) => error!("slot update completion handler gone"),
                }
            }
        }
    }
}
