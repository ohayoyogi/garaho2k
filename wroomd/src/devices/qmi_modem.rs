use super::qmi_common::{dms, nas, uim, voice, QmiService, Subscription};
use super::util::{gsm8_decode, ucs2le_decode};
use super::{
    Action, ActionError, CallID, CallState, CallStatus, CardStatus, Code, CodeKind, DeviceID,
    Direction, Lock, NetworkState, NetworkStatus, SlotID, SlotStatus,
};
use crate::context::StateContext;
use futures::future::BoxFuture;
use futures::stream::{self, StreamExt, TryStreamExt};
use log::{debug, info};
use qmi::{check_result, QmiMessage};
use std::collections::HashMap;

// This is currently the same as Subscription, but we might need more clients
// in the future
#[derive(Clone, Copy, Debug, Eq, Hash, PartialEq)]
pub enum Client {
    Primary,
    Secondary,
    Tertiary,
}

pub trait QmiDevice {
    fn close(&self, cid: Client) -> BoxFuture<'_, ()>;
    fn send_msg<'a>(
        &'a self,
        ctx: &'a StateContext,
        cid: Client,
        service: QmiService,
        data: Vec<u8>,
    ) -> BoxFuture<'a, Result<(), ActionError>>;
}

async fn slot_from_client(ctx: &StateContext, cid: Client) -> Result<u32, ActionError> {
    let sid = match cid {
        Client::Primary => 0,
        Client::Secondary => 1,
        Client::Tertiary => 2,
    };
    let index = ctx
        .with(move |state| {
            let index = state.qmi_session_slots[sid];
            (state, index)
        })
        .await?;
    index.ok_or(ActionError::NoSlotSubscription)
}

async fn slot_to_client(ctx: &StateContext, slot: u32) -> Result<Client, ActionError> {
    let index = ctx
        .with(move |state| {
            let index = state.qmi_slot_sessions[slot as usize];
            (state, index)
        })
        .await?
        .ok_or(ActionError::NoSlotSubscription)?;
    match index {
        0 => Ok(Client::Primary),
        1 => Ok(Client::Secondary),
        2 => Ok(Client::Tertiary),
        _ => Err(ActionError::NoSlotSubscription),
    }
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

async fn process_dms_resp(
    ctx: &StateContext,
    _dev: DeviceID,
    txn_id: u16,
    msg: dms::Resp,
) -> Result<(), ActionError> {
    debug!("The message is a response: {:#?}", msg);
    match msg {
        dms::Resp::SetOperatingMode { result } => process_response(ctx, txn_id, result).await,
    }
}

async fn process_nas_resp(
    ctx: &StateContext,
    _dev: DeviceID,
    txn_id: u16,
    msg: nas::Resp,
) -> Result<(), ActionError> {
    debug!("The message is a response: {:#?}", msg);
    match msg {
        nas::Resp::RegisterIndications { result } => process_response(ctx, txn_id, result).await,
        nas::Resp::BindSubscription { result } => process_response(ctx, txn_id, result).await,
        nas::Resp::ConfigurePLMNNameReporting { result } => {
            process_response(ctx, txn_id, result).await
        }
    }
}

async fn process_nas_ind(
    ctx: &StateContext,
    dev: DeviceID,
    cid: Client,
    data: &[u8],
) -> Result<(), ActionError> {
    let (_txn_id, msg) = nas::Ind::from_bytes(data)?;
    let slot = SlotID {
        device: dev,
        slot: slot_from_client(ctx, cid).await?,
    };
    debug!("The message is an indication: {:#?}", msg);
    match msg {
        nas::Ind::ServingSystem {
            serving_system,
            roaming_indicator,
            ..
        } => {
            let ss = serving_system.ok_or(ActionError::Other(String::from(
                "QMI ServingSystem indication missing serving system",
            )))?;
            use nas::AttachState as AS;
            use nas::RegistrationState as RS;
            let new_state = match ss.cs_attach {
                AS::Unknown | AS::Detached => NetworkState::Unavailable,
                AS::Attached => match ss.registration {
                    RS::NotRegistered | RS::Unknown => NetworkState::Unavailable,
                    RS::Registered => NetworkState::Registered,
                    RS::Searching => NetworkState::Searching,
                    RS::Denied => NetworkState::Denied,
                },
            };
            ctx.update_slot(slot, move |SlotStatus { card, network }| SlotStatus {
                card: card.clone(),
                network: NetworkStatus {
                    signal: network.signal,
                    state: new_state,
                    operator: network.operator.clone(),
                    roaming: match roaming_indicator {
                        Some(ind) => match ind {
                            nas::RoamingIndicator::On => true,
                            nas::RoamingIndicator::Off => false,
                        },
                        None => network.roaming,
                    },
                },
            })
            .await
        }
        nas::Ind::CurrentPLMNName { spn, .. } => {
            let spn = spn.ok_or(ActionError::Other(String::from(
                "QMI PLMN name indication missing SPN",
            )))?;
            let name = match spn.encoding {
                nas::Encoding::GSM8 => gsm8_decode(&spn.name),
                nas::Encoding::UCS2LE => ucs2le_decode(&spn.name),
            };
            ctx.update_slot(slot, move |SlotStatus { card, network }| SlotStatus {
                card: card.clone(),
                network: NetworkStatus {
                    signal: network.signal,
                    state: network.state.clone(),
                    operator: name,
                    roaming: network.roaming,
                },
            })
            .await
        }
    }
}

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
            ctx.update_slot(slot, move |SlotStatus { network, .. }| SlotStatus {
                card,
                network: network.clone(),
            })
            .await?;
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

async fn process_call_status(
    ctx: &StateContext,
    slot: &SlotID,
    ci: Vec<voice::CallInfo>,
    rpn: Option<Vec<voice::CallNumberInfo>>,
) -> Result<(), ActionError> {
    let numbers: HashMap<u8, String> = rpn
        .into_iter()
        .flatten()
        .map(|ni| (ni.id, ni.number))
        .collect();
    let call_updates = ci.into_iter().map(|info| {
        let direction = match info.dir {
            voice::CallDirection::Unknown => Direction::Unknown,
            voice::CallDirection::Outgoing => Direction::Outgoing,
            voice::CallDirection::Incoming => Direction::Incoming,
        };
        let state = match info.state {
            voice::CallState::Origination => CallState::Initializing,
            voice::CallState::Incoming => CallState::Ringing, // in
            voice::CallState::Conversation => CallState::Active,
            voice::CallState::CCInProgress => CallState::Initializing,
            voice::CallState::Alerting => CallState::Ringing, // out
            voice::CallState::Hold => CallState::Hold,
            voice::CallState::Waiting => CallState::Waiting,
            voice::CallState::Disconnecting => CallState::Ending,
            // voice::CallState::End is handled below by removing the call
            _ => CallState::Unknown,
        };
        let call = CallID {
            slot: slot.clone(),
            call: info.id as u32,
        };
        match info.state {
            voice::CallState::Unknown | voice::CallState::End => (call, None),
            _ => (
                call,
                Some((numbers.get(&info.id).cloned(), direction, state)),
            ),
        }
    });
    stream::iter(call_updates)
        .map(Ok)
        .try_for_each(|(call, status)| async move {
            match status {
                Some((new_number, direction, state)) => {
                    ctx.update_call(call, move |CallStatus { number, .. }| CallStatus {
                        number: match new_number {
                            Some(n) => n,
                            None => number.clone(),
                        },
                        direction,
                        state,
                    })
                    .await
                }
                None => ctx.remove_call(call).await,
            }
        })
        .await?;
    Ok(())
}

async fn process_voice_resp(
    ctx: &StateContext,
    _dev: DeviceID,
    txn_id: u16,
    msg: voice::Resp,
) -> Result<(), ActionError> {
    debug!("The message is a response: {:#?}", msg);
    match msg {
        voice::Resp::RegisterIndications { result } => process_response(ctx, txn_id, result).await,
        voice::Resp::DialCall { result, .. } => process_response(ctx, txn_id, result).await,
        voice::Resp::EndCall { result, .. } => process_response(ctx, txn_id, result).await,
        voice::Resp::AnswerCall { result, .. } => process_response(ctx, txn_id, result).await,
        voice::Resp::BindSubscription { result } => process_response(ctx, txn_id, result).await,
    }
}

async fn process_voice_ind(
    ctx: &StateContext,
    dev: DeviceID,
    cid: Client,
    data: &[u8],
) -> Result<(), ActionError> {
    let (_txn_id, msg) = voice::Ind::from_bytes(data)?;
    debug!("The message is an indication: {:#?}", msg);
    match msg {
        voice::Ind::AllCallStatus {
            call_info,
            remote_party_number,
        } => match call_info {
            Some(ci) => {
                process_call_status(
                    ctx,
                    &SlotID {
                        device: dev.clone(),
                        slot: slot_from_client(ctx, cid).await?,
                    },
                    ci,
                    remote_party_number,
                )
                .await
            }
            None => Err(ActionError::Other(String::from("No QMI call info found"))),
        },
    }
}

async fn process_dms_msg(
    ctx: &StateContext,
    dev: DeviceID,
    _cid: Client,
    data: &[u8],
) -> Result<(), ActionError> {
    match dms::Resp::from_bytes(data) {
        Ok((txn_id, resp)) => process_dms_resp(ctx, dev, txn_id, resp).await,
        // Err(qmi::Error::UnexpectedType) => process_dms_ind(ctx, dev, data).await,
        Err(err) => Err(err.into()),
    }
}

async fn process_nas_msg(
    ctx: &StateContext,
    dev: DeviceID,
    cid: Client,
    data: &[u8],
) -> Result<(), ActionError> {
    match nas::Resp::from_bytes(data) {
        Ok((txn_id, resp)) => process_nas_resp(ctx, dev, txn_id, resp).await,
        Err(qmi::Error::UnexpectedType) => process_nas_ind(ctx, dev, cid, data).await,
        Err(err) => Err(err.into()),
    }
}

async fn process_uim_msg(
    ctx: &StateContext,
    dev: DeviceID,
    _cid: Client,
    data: &[u8],
) -> Result<(), ActionError> {
    match uim::Resp::from_bytes(data) {
        Ok((txn_id, resp)) => process_uim_resp(ctx, dev, txn_id, resp).await,
        Err(qmi::Error::UnexpectedType) => process_uim_ind(ctx, dev, data).await,
        Err(err) => Err(err.into()),
    }
}

async fn process_voice_msg(
    ctx: &StateContext,
    dev: DeviceID,
    cid: Client,
    data: &[u8],
) -> Result<(), ActionError> {
    match voice::Resp::from_bytes(data) {
        Ok((txn_id, resp)) => process_voice_resp(ctx, dev, txn_id, resp).await,
        Err(qmi::Error::UnexpectedType) => process_voice_ind(ctx, dev, cid, data).await,
        Err(err) => Err(err.into()),
    }
}

pub async fn process_msg(
    ctx: &StateContext,
    dev: DeviceID,
    cid: Client,
    service: QmiService,
    data: &[u8],
) -> Result<(), ActionError> {
    debug!("{:?} message on {:?}, client {:?}", service, dev, cid);
    match service {
        QmiService::DMS => process_dms_msg(ctx, dev, cid, data).await,
        QmiService::NAS => process_nas_msg(ctx, dev, cid, data).await,
        QmiService::UIM => process_uim_msg(ctx, dev, cid, data).await,
        QmiService::Voice => process_voice_msg(ctx, dev, cid, data).await,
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
    cid: Client,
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
    d.send_msg(ctx, cid, service, msg.to_bytes(txn_id)?).await?;
    ctx.wait(txn_id as u32).await
}

pub async fn action(
    d: &impl QmiDevice,
    ctx: &StateContext,
    act: Action,
) -> Result<(), ActionError> {
    match act {
        Action::QmiInitService(service) => match service {
            QmiService::DMS => {
                transaction(
                    d,
                    ctx,
                    Client::Primary,
                    QmiService::DMS,
                    dms::Req::SetOperatingMode {
                        mode: Some(dms::OperatingMode::Online),
                    },
                )
                .await
            }
            QmiService::NAS => {
                let msg = nas::Req::RegisterIndications {
                    system_selection_preference: Some(0),
                    ddtm_events: Some(0),
                    serving_system_events: Some(1),
                    dual_standby_preference: Some(0),
                    subscription_info: Some(0),
                    network_time: Some(0),
                    system_info: Some(0),
                    signal_info: Some(0),
                    error_rate: Some(0),
                    hdr_new_uati_assigned: Some(0),
                    hdr_session_closed: Some(0),
                    managed_roaming: Some(0),
                    current_plmn_name: Some(1),
                    embms_status: Some(0),
                    rf_band_info: Some(0),
                    network_reject_info: None,
                };
                // The order here is important.
                // 1. Initialize client 1.
                let msg2 = msg.clone();
                transaction(d, ctx, Client::Primary, QmiService::NAS, msg).await?;

                // 2. Try binding the primary subscription.
                //    If this fails, we use the primary client as-is.
                transaction(
                    d,
                    ctx,
                    Client::Primary,
                    QmiService::NAS,
                    nas::Req::BindSubscription {
                        subscription: Some(Subscription::Primary),
                    },
                )
                .await?;

                // 3. Try binding the secondary subscription to client 2.
                //    If this fails, the secondary client will **not** be used.
                match transaction(
                    d,
                    ctx,
                    Client::Secondary,
                    QmiService::NAS,
                    nas::Req::BindSubscription {
                        subscription: Some(Subscription::Secondary),
                    },
                )
                .await
                {
                    Ok(_) => (),
                    Err(e) => {
                        d.close(Client::Secondary).await;
                        info!("Secondary subscription unsupported: {e}");
                        return Ok(());
                    }
                }
                // 4. If this succeeds, initialize client 2.
                let msg3 = msg2.clone();
                transaction(d, ctx, Client::Secondary, QmiService::NAS, msg2).await?;

                // 5. Do the same with client 3 and the tertiary subscription.
                //    If this fails, the tertiary client will **not** be used.
                match transaction(
                    d,
                    ctx,
                    Client::Tertiary,
                    QmiService::NAS,
                    nas::Req::BindSubscription {
                        subscription: Some(Subscription::Tertiary),
                    },
                )
                .await
                {
                    Ok(_) => (),
                    Err(e) => {
                        d.close(Client::Tertiary).await;
                        info!("Tertiary subscription unsupported: {e}");
                        return Ok(());
                    }
                }
                transaction(d, ctx, Client::Tertiary, QmiService::NAS, msg3).await
            }
            QmiService::UIM => {
                transaction(
                    d,
                    ctx,
                    Client::Primary,
                    QmiService::UIM,
                    uim::Req::GetCardStatus { extended: Some(1) },
                )
                .await?;
                transaction(
                    d,
                    ctx,
                    Client::Primary,
                    QmiService::UIM,
                    uim::Req::RegisterEvents {
                        mask: Some(uim::EVENT_EXTENDED_CARD_STATUS),
                    },
                )
                .await
            }
            QmiService::Voice => {
                let msg = voice::Req::RegisterIndications {
                    dtmf_events: Some(0),
                    voice_privacy_events: Some(0),
                    sups_notifications: Some(0),
                    call_notifications: Some(1),
                    handover_events: Some(0),
                    speech_codec_events: Some(0),
                    ussd_notifications: Some(0),
                    modification_events: Some(0),
                    uus_events: Some(0),
                    aoc_events: Some(0),
                    conference_events: Some(0),
                    ext_burst_ii_events: Some(0),
                    mt_page_miss_events: Some(0),
                };
                // See comments above for NAS.
                let msg2 = msg.clone();
                transaction(d, ctx, Client::Primary, QmiService::Voice, msg).await?;
                transaction(
                    d,
                    ctx,
                    Client::Primary,
                    QmiService::Voice,
                    voice::Req::BindSubscription {
                        subscription: Some(Subscription::Primary),
                    },
                )
                .await?;
                match transaction(
                    d,
                    ctx,
                    Client::Secondary,
                    QmiService::Voice,
                    voice::Req::BindSubscription {
                        subscription: Some(Subscription::Secondary),
                    },
                )
                .await
                {
                    Ok(_) => (),
                    Err(e) => {
                        d.close(Client::Secondary).await;
                        info!("Secondary subscription unsupported: {e}");
                        return Ok(());
                    }
                }
                let msg3 = msg2.clone();
                transaction(d, ctx, Client::Secondary, QmiService::Voice, msg2).await?;
                match transaction(
                    d,
                    ctx,
                    Client::Tertiary,
                    QmiService::Voice,
                    voice::Req::BindSubscription {
                        subscription: Some(Subscription::Tertiary),
                    },
                )
                .await
                {
                    Ok(_) => (),
                    Err(e) => {
                        d.close(Client::Tertiary).await;
                        info!("Tertiary subscription unsupported: {e}");
                        return Ok(());
                    }
                }
                transaction(d, ctx, Client::Tertiary, QmiService::Voice, msg3).await
            }
            _ => Ok(()),
        },
        Action::QmiReloadCardStatus => {
            transaction(
                d,
                ctx,
                Client::Primary,
                QmiService::UIM,
                uim::Req::GetCardStatus { extended: Some(1) },
            )
            .await
        }
        Action::ActivateCard(this_slot) => {
            let this_slot_id = this_slot.slot;
            let updates: Vec<(u32, u32, Vec<u8>)> = ctx
                .with(move |state| {
                    let nsessions = state.qmi_session_slots.len() as u32;
                    let updates = state
                        .qmi_session_slots
                        .iter()
                        .flatten()
                        .filter(|slot_id| **slot_id != this_slot_id)
                        .zip(1..nsessions)
                        .chain([(&this_slot_id, 0)])
                        .filter_map(|(slot_id, index)| {
                            state
                                .aids
                                .get(slot_id)
                                .map(|aid| (index, *slot_id, aid.to_vec()))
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
                        Client::Primary,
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
                        Client::Primary,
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
                Client::Primary,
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
                Client::Primary,
                QmiService::UIM,
                unblock_card(slot.slot, &code_kind, &puk, &new_code)?,
            )
            .await
        }
        Action::Dial { slot, number } => {
            transaction(
                d,
                ctx,
                slot_to_client(ctx, slot.slot).await?,
                QmiService::Voice,
                voice::Req::DialCall {
                    number: Some(qmi::Unprefixed(number)),
                    ty: Some(voice::CallType::Voice),
                },
            )
            .await
        }
        Action::Accept(call) => {
            let call_id: u8 = call
                .call
                .try_into()
                .expect("invalid call ID passed to QMI backend");
            transaction(
                d,
                ctx,
                slot_to_client(ctx, call.slot.slot).await?,
                QmiService::Voice,
                voice::Req::AnswerCall { id: Some(call_id) },
            )
            .await
        }
        Action::Hangup(call) => {
            let call_id: u8 = call
                .call
                .try_into()
                .expect("invalid call ID passed to QMI backend");
            transaction(
                d,
                ctx,
                slot_to_client(ctx, call.slot.slot).await?,
                QmiService::Voice,
                voice::Req::EndCall { id: Some(call_id) },
            )
            .await
        }
        _ => {
            debug!("action not implemented: {:?}", act);
            Ok(())
        }
    }
}
