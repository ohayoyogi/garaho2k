use super::qmi_common::{uim, QmiService};
use super::{Action, ActionError, CardStatus, Code, CodeKind, DeviceID, Lock, SlotID, SlotStatus};
use crate::context::StateContext;
use futures::future::BoxFuture;
use futures::stream::{self, StreamExt, TryStreamExt};
use log::debug;
use qmi::{check_result, QmiMessage};
use std::collections::HashMap;

pub trait QmiDevice {
    fn send_msg<'a>(
        &'a self,
        ctx: &'a StateContext,
        service: QmiService,
        data: Vec<u8>,
    ) -> BoxFuture<'a, Result<(), ActionError>>;
}

/*
pub fn init_uim() -> Vec<uim::Req> {
    vec![
        uim::Req::GetCardStatus { extended: Some(1) },
        uim::Req::RegisterEvents {
            mask: Some(uim::EVENT_EXTENDED_CARD_STATUS),
        },
    ]
}
*/

pub fn card_status_from_app(card: &uim::CardInfo, priority: u32, app: &uim::AppInfo) -> CardStatus {
    fn code(kind: CodeKind, info: &uim::PinInfo) -> Code {
        Code {
            kind,
            retries: info.retries as u32,
            unblock_retries: info.puk_retries as u32,
            verified: matches!(
                info.state,
                uim::PinState::Verified | uim::PinState::Disabled,
            ),
        }
    }
    use CodeKind::*;
    CardStatus {
        priority,
        lock: match app.state {
            uim::AppState::PinRequired => Lock::PIN,
            uim::AppState::PukRequired => Lock::PUK,
            uim::AppState::PersoRequired => Lock::Personalization,
            uim::AppState::PermanentlyBlocked => Lock::Permanent,
            _ => Lock::None,
        },
        codes: vec![
            match app.main_pin {
                uim::MainPinType::PIN1 => code(PIN1, &app.pin1),
                uim::MainPinType::UPIN => code(UPIN, &card.upin),
            },
            code(PIN2, &app.pin2),
        ],
    }
}

async fn process_card_status(
    ctx: &StateContext,
    dev: &DeviceID,
    cs: uim::CardStatus,
) -> Result<(), ActionError> {
    // The card with the highest priority is the primary subscription,
    // so we have priorities ranging from 1 to the number of subscriptions
    // in reverse order.
    // A priority of 0 indicates that the card is not used.
    let priorities: HashMap<u8, u32> = cs
        .index_gw
        .iter()
        .zip((1..=(cs.index_gw.len() as u32)).rev())
        .map(|(sess, prio)| (sess.slot, prio))
        .collect();
    let nslots = cs.cards.len() as u32;
    let session_slots: Vec<Option<u32>> = cs
        .index_gw
        .into_iter()
        .map(|sess| {
            if (sess.slot as u32) < nslots {
                Some(sess.slot as u32)
            } else {
                None
            }
        })
        .collect();
    let slot_sessions: Vec<Option<u32>> = (0..nslots)
        .map(|i| {
            session_slots
                .iter()
                .zip(0..)
                .find_map(|(slot, j)| if *slot == Some(i) { Some(j) } else { None })
        })
        .collect();
    let slot_updates = cs.cards.into_iter().zip(0..).map(|(card, id)| {
        let new_card_status = match card.state {
            uim::CardState::Present => card
                .applications
                .iter()
                .find(|app| matches!(app.ty, uim::AppType::SIM | uim::AppType::USIM))
                .map(|app| {
                    (
                        card_status_from_app(&card, *priorities.get(&id).unwrap_or(&0), app),
                        app.aid.clone(),
                    )
                }),
            _ => None,
        };
        let slot = SlotID {
            device: dev.clone(),
            slot: id as u32,
        };
        match new_card_status {
            Some((card, aid)) => (slot, Some(card), Some(aid)),
            None => (slot, None, None),
        }
    });
    ctx.with(move |mut state| {
        state.qmi_session_slots = session_slots.clone();
        state.qmi_slot_sessions = slot_sessions.clone();
        (state, ())
    })
    .await?;
    stream::iter(slot_updates)
        .map(Ok)
        .try_for_each(|(slot, card, aid)| async move {
            let slot_id = slot.slot;
            ctx.update_slot(slot, move |_| SlotStatus { card }).await?;
            ctx.with(move |mut state| {
                match &aid {
                    Some(aid) => state.aids.insert(slot_id, aid.clone()),
                    None => state.aids.remove(&slot_id),
                };
                (state, ())
            })
            .await
        })
        .await?;
    Ok(())
}

async fn process_response(
    ctx: &StateContext,
    txn_id: u16,
    result: Option<qmi::QmiResult>,
) -> Result<(), ActionError> {
    ctx.complete(
        txn_id as u32,
        check_result(result.as_ref()).map_err(|e| e.into()),
    )
    .await
}

async fn process_uim_resp(
    ctx: &StateContext,
    dev: DeviceID,
    txn_id: u16,
    msg: uim::Resp,
) -> Result<(), ActionError> {
    debug!("The message is a response: {:#?}", msg);
    match msg {
        uim::Resp::RegisterEvents { result } => process_response(ctx, txn_id, result).await,
        uim::Resp::GetCardStatus {
            result,
            card_status,
        } => {
            process_response(ctx, txn_id, result).await?;
            match card_status {
                Some(cs) => process_card_status(ctx, &dev, cs).await,
                None => Err(ActionError::Other(String::from(
                    "No QMI extended card status found",
                ))),
            }
        }
        uim::Resp::VerifyPin { result, .. } => {
            process_response(ctx, txn_id, result).await?;
            ctx.action(Action::QmiReloadCardStatus).await
        }
        uim::Resp::UnblockPin { result, .. } => {
            process_response(ctx, txn_id, result).await?;
            ctx.action(Action::QmiReloadCardStatus).await
        }
        uim::Resp::ChangeProvisioningSession { result } => {
            process_response(ctx, txn_id, result).await
        }
    }
}

async fn process_uim_ind(
    ctx: &StateContext,
    dev: DeviceID,
    data: &[u8],
) -> Result<(), ActionError> {
    let (_txn_id, msg) = uim::Ind::from_bytes(data)?;
    debug!("The message is an indication: {:#?}", msg);
    match msg {
        uim::Ind::CardStatus { card_status } => match card_status {
            Some(cs) => process_card_status(ctx, &dev, cs).await,
            None => Err(ActionError::Other(String::from(
                "No QMI extended card status found",
            ))),
        },
    }
}

async fn process_uim_msg(
    ctx: &StateContext,
    dev: DeviceID,
    data: &[u8],
) -> Result<(), ActionError> {
    match uim::Resp::from_bytes(data) {
        Ok((txn_id, resp)) => process_uim_resp(ctx, dev, txn_id, resp).await,
        Err(qmi::Error::UnexpectedType) => process_uim_ind(ctx, dev, data).await,
        Err(err) => Err(err.into()),
    }
}

pub async fn process_msg(
    ctx: &StateContext,
    dev: DeviceID,
    service: QmiService,
    data: &[u8],
) -> Result<(), ActionError> {
    debug!("{:#?} message on {:#?}", service, dev);
    match service {
        QmiService::UIM => process_uim_msg(ctx, dev, data).await,
        _ => Ok(()),
    }
}

pub fn session_from_slot(slot: u32) -> Result<uim::SessionType, qmi::Error> {
    match slot {
        0 => Ok(uim::SessionType::CardSlot1),
        1 => Ok(uim::SessionType::CardSlot2),
        2 => Ok(uim::SessionType::CardSlot3),
        3 => Ok(uim::SessionType::CardSlot4),
        4 => Ok(uim::SessionType::CardSlot5),
        _ => Err(qmi::Error::Message(String::from("Slot index out of range"))),
    }
}

pub fn provisioning_session_from_index(i: u32) -> Result<uim::SessionType, qmi::Error> {
    match i {
        0 => Ok(uim::SessionType::PrimaryGwProvisioning),
        1 => Ok(uim::SessionType::SecondaryGwProvisioning),
        2 => Ok(uim::SessionType::TertiaryGwProvisioning),
        3 => Ok(uim::SessionType::QuaternaryGwProvisioning),
        4 => Ok(uim::SessionType::QuinaryGwProvisioning),
        _ => Err(qmi::Error::Message(String::from(
            "Session index out of range",
        ))),
    }
}

pub fn unlock_card(slot: u32, code_kind: &CodeKind, code: &str) -> Result<uim::Req, qmi::Error> {
    Ok(uim::Req::VerifyPin {
        session: Some(uim::SessionInfo {
            session: session_from_slot(slot)?,
            aid: vec![], // does not matter here, we're operating at card level
        }),
        pin: Some(uim::VerifyPinInfo {
            id: match code_kind {
                CodeKind::PIN1 => uim::PinId::PIN1,
                CodeKind::PIN2 => uim::PinId::PIN2,
                CodeKind::UPIN => uim::PinId::UPIN,
            },
            value: code.to_string(),
        }),
    })
}

pub fn unblock_card(
    slot: u32,
    code_kind: &CodeKind,
    puk: &str,
    new: &str,
) -> Result<uim::Req, qmi::Error> {
    Ok(uim::Req::UnblockPin {
        session: Some(uim::SessionInfo {
            session: session_from_slot(slot)?,
            aid: vec![], // does not matter here, we're operating at card level
        }),
        pin: Some(uim::UnblockPinInfo {
            id: match code_kind {
                CodeKind::PIN1 => uim::PinId::PIN1,
                CodeKind::PIN2 => uim::PinId::PIN2,
                CodeKind::UPIN => uim::PinId::UPIN,
            },
            puk: puk.to_string(),
            new_pin: new.to_string(),
        }),
    })
}

pub fn change_provisioning_session(
    index: u32,
    slot: u32,
    aid: &[u8],
) -> Result<uim::Req, qmi::Error> {
    Ok(uim::Req::ChangeProvisioningSession {
        session_change: Some(uim::SessionChange {
            session: provisioning_session_from_index(index)?,
            activate: 1,
        }),
        application: Some(uim::AppProvisioningInfo {
            slot: (slot + 1) as u8,
            aid: aid.to_vec(),
        }),
    })
}

pub fn deactivate_provisioning_session(index: u32) -> Result<uim::Req, qmi::Error> {
    Ok(uim::Req::ChangeProvisioningSession {
        session_change: Some(uim::SessionChange {
            session: provisioning_session_from_index(index)?,
            activate: 0,
        }),
        application: None,
    })
}

async fn transaction(
    d: &impl QmiDevice,
    ctx: &StateContext,
    service: QmiService,
    msg: impl QmiMessage + std::fmt::Debug,
) -> Result<(), ActionError> {
    debug!("request: {:#?}", msg);
    let txn_id = ctx
        .with(|mut state| {
            let txn_id = state.qmi_txn_id;
            state.qmi_txn_id += 1;
            (state, txn_id.0)
        })
        .await?;
    d.send_msg(ctx, service, msg.to_bytes(txn_id)?).await?;
    ctx.wait(txn_id as u32).await
}

pub async fn action(
    d: &impl QmiDevice,
    ctx: &StateContext,
    act: Action,
) -> Result<(), ActionError> {
    match act {
        Action::QmiInitService(service) => match service {
            QmiService::UIM => {
                transaction(
                    d,
                    ctx,
                    QmiService::UIM,
                    uim::Req::GetCardStatus { extended: Some(1) },
                )
                .await?;
                transaction(
                    d,
                    ctx,
                    QmiService::UIM,
                    uim::Req::RegisterEvents {
                        mask: Some(uim::EVENT_EXTENDED_CARD_STATUS),
                    },
                )
                .await
            }
            _ => Ok(()),
        },
        Action::QmiReloadCardStatus => {
            transaction(
                d,
                ctx,
                QmiService::UIM,
                uim::Req::GetCardStatus { extended: Some(1) },
            )
            .await
        }
        Action::ActivateCard(this_slot) => {
            let this_slot_id = this_slot.slot;
            let updates = ctx
                .with(move |state| {
                    let nsessions = state.qmi_session_slots.len() as u32;
                    let updates: Vec<(u32, u32, Vec<u8>)> = state
                        .qmi_session_slots
                        .iter()
                        .zip(1..nsessions)
                        .chain([(&Some(this_slot_id), 0)])
                        .filter_map(|(slot, index)| {
                            slot.and_then(|slot_id| {
                                state
                                    .aids
                                    .get(&slot_id)
                                    .cloned()
                                    .map(|aid| (index, slot_id, aid))
                            })
                        })
                        .collect();
                    (state, updates)
                })
                .await?;
            stream::iter(updates)
                .map(Ok)
                .try_for_each(|(index, slot_id, aid)| async move {
                    transaction(
                        d,
                        ctx,
                        QmiService::UIM,
                        change_provisioning_session(index, slot_id, &aid)?,
                    )
                    .await
                })
                .await
        }
        Action::DeactivateCard(slot) => {
            let slot_id = slot.slot;
            let index = ctx
                .with(move |state| {
                    let index = state.qmi_slot_sessions[slot_id as usize];
                    (state, index)
                })
                .await?;
            match index {
                Some(index) => {
                    transaction(
                        d,
                        ctx,
                        QmiService::UIM,
                        deactivate_provisioning_session(index)?,
                    )
                    .await
                }
                None => Ok(()),
            }
        }
        Action::UnlockCard {
            slot,
            code_kind,
            code,
        } => {
            transaction(
                d,
                ctx,
                QmiService::UIM,
                unlock_card(slot.slot, &code_kind, &code)?,
            )
            .await
        }
        Action::UnblockCard {
            slot,
            code_kind,
            puk,
            new_code,
        } => {
            transaction(
                d,
                ctx,
                QmiService::UIM,
                unblock_card(slot.slot, &code_kind, &puk, &new_code)?,
            )
            .await
        }
        _ => {
            debug!("action not implemented: {:#?}", act);
            Ok(())
        }
    }
}
