use crate::context::StateContext;
use crate::dbus;
use crate::devices::{self, Action, DeviceHandle, State};
use crate::event::{DBusEvent, Event, ResultSender};
use futures::stream::{self, StreamExt};
use log::{debug, error, trace};
use std::collections::HashMap;
use zbus::Connection;

fn action(handle: impl DeviceHandle + Send + 'static, a: Action, sender: Option<ResultSender>) {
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
    let (ctx, ctx_rx, ctx_dbus_rx) = StateContext::new();

    let init_stream = stream::iter(vec![Event::Action(Action::QrtrInit, None)]);
    let mut stream = Box::pin(init_stream.chain(ctx_rx));

    let mut handlers = HashMap::<u32, ResultSender>::new();

    // There is only one QRTR device. TODO: implement more device types
    let qrtr = devices::qrtr::QrtrDevice::new(ctx.clone()).expect("failed to create qrtr device");
    let mut state = State {
        qmi: Default::default(),
        qrtr: devices::qrtr::State::new(qrtr),
    };

    tokio::spawn(async move {
        let mut stream = Box::pin(ctx_dbus_rx);
        while let Some(event) = stream.next().await {
            match event {
                DBusEvent::UpdateSlot(id, update, tx) => {
                    trace!("[D-Bus] Event::UpdateSlot {:#?}", id);
                    let r = match dbus::update_slot(&conn, &ctx, &id, update).await {
                        Ok(_) => Ok(()),
                        Err(e) => Err(e.into()),
                    };
                    match tx.send(r) {
                        Ok(_) => (),
                        Err(_) => error!("slot update completion handler gone"),
                    }
                }
                DBusEvent::UpdateCall(id, update, tx) => {
                    trace!("[D-Bus] Event::UpdateCall {:#?}", id);
                    let r = match dbus::update_call(&conn, &ctx, &id, update).await {
                        Ok(_) => Ok(()),
                        Err(e) => Err(e.into()),
                    };
                    match tx.send(r) {
                        Ok(_) => (),
                        Err(_) => error!("call update completion handler gone"),
                    }
                }
                DBusEvent::RemoveCall(id, tx) => {
                    trace!("[D-Bus] Event::RemoveCall {:#?}", id);
                    let r = match dbus::remove_call(&conn, &id).await {
                        Ok(_) => Ok(()),
                        Err(e) => Err(e.into()),
                    };
                    match tx.send(r) {
                        Ok(_) => (),
                        Err(_) => error!("call removal completion handler gone"),
                    }
                }
                DBusEvent::UpdateNet(id, update, tx) => {
                    trace!("[D-Bus] Event::UpdateNet {:#?}", id);
                    let r = match dbus::update_net(&conn, &ctx, &id, update).await {
                        Ok(_) => Ok(()),
                        Err(e) => Err(e.into()),
                    };
                    match tx.send(r) {
                        Ok(_) => (),
                        Err(_) => error!("network update completion handler gone"),
                    }
                }
                DBusEvent::RemoveNet(id, tx) => {
                    trace!("[D-Bus] Event::RemoveNet {:#?}", id);
                    let r = match dbus::remove_net(&conn, &id).await {
                        Ok(_) => Ok(()),
                        Err(e) => Err(e.into()),
                    };
                    match tx.send(r) {
                        Ok(_) => (),
                        Err(_) => error!("network removal completion handler gone"),
                    }
                }
            }
            trace!("Finished processing D-Bus event");
        }
    });

    while let Some(event) = stream.next().await {
        match event {
            Event::Action(a, sender) => {
                trace!("Event::Action {:?}", a);
                action(state.qrtr.handle.clone(), a, sender);
            }
            Event::Wait(token, tx) => {
                debug!("waiting for {token}");
                handlers.insert(token, tx);
            }
            Event::Complete(token, result) => match handlers.remove(&token) {
                Some(tx) => {
                    debug!("{token} completed");
                    match tx.send(result) {
                        Ok(_) => (),
                        Err(_) => error!("completion handler gone"),
                    }
                }
                None => error!("got unexpected completion {token}"),
            },
            Event::StateUpdate(visitor) => {
                trace!("Event::StateUpdate");
                let (new_state, ok) = visitor.visit(state);
                state = new_state;
                if !ok {
                    error!("state handler disconnected");
                }
            }
        }
        trace!("Finished processing event");
    }
}
