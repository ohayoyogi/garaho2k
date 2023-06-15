use crate::context::{spawn_context, DBusEvent, ResultSender};
use crate::dbus;
use crate::devices::{self, Action, DeviceHandle, DeviceID};
use futures::channel::mpsc;
use futures::stream::{self, StreamExt};
use log::{debug, error, trace};
use zbus::Connection;

pub async fn track_state(conn: Connection) {
    let (action_tx, action_rx) = mpsc::unbounded::<(Action, Option<ResultSender>)>();
    let (dbus_tx, dbus_rx) = mpsc::unbounded::<DBusEvent>();
    let init_stream = stream::iter(vec![(Action::QrtrInit, None)]);
    let mut stream = Box::pin(init_stream.chain(action_rx));

    // There is only one QRTR device. TODO: implement more device types
    let qrtr =
        devices::qmi::qrtr::QrtrBundle::new(DeviceID::QRTR, action_tx.clone(), dbus_tx.clone());

    tokio::spawn(async move {
        let ctx = spawn_context((), action_tx, dbus_tx);
        let mut stream = Box::pin(dbus_rx);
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

    while let Some((a, sender)) = stream.next().await {
        debug!("starting action {:#?}", a);
        let handle = qrtr.clone();
        tokio::spawn(async move {
            let result = handle.action(a).await;
            debug!("action completed");
            if let Some(tx) = sender {
                match tx.send(result) {
                    Ok(_) => (),
                    Err(_) => error!("action completion handler gone"),
                }
            }
        });
        trace!("Finished processing action");
    }
}
