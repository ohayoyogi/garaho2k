use super::qmi_common::{uim, QmiService};
use super::{
    Action, ActionError, CardStatus, Code, CodeKind, DeviceID, Event, Lock, SlotID, SlotStatus, Txn,
};
use log::debug;
use qmi::{check_result, QmiMessage, Result};

pub fn init_uim() -> Vec<uim::Req> {
    vec![
        uim::Req::GetCardStatus { extended: Some(1) },
        uim::Req::RegisterEvents {
            mask: Some(uim::EVENT_EXTENDED_CARD_STATUS),
        },
    ]
}

pub fn card_status_from_app(card: &uim::CardInfo, app: &uim::AppInfo) -> CardStatus {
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

fn process_card_status(dev: &DeviceID, cs: uim::CardStatus) -> Result<Vec<Event>> {
    let slot_updates = cs
        .cards
        .into_iter()
        .enumerate()
        .map(|(id, card)| {
            Event::UpdateSlot(
                SlotID {
                    device: dev.clone(),
                    slot: id,
                },
                Box::new(move |_| SlotStatus {
                    card: match card.state {
                        uim::CardState::Present => {
                            let sim_application = card.applications.iter().find(|app| {
                                matches!(app.ty, uim::AppType::SIM | uim::AppType::USIM)
                            });
                            sim_application.map(|app| card_status_from_app(&card, app))
                        }
                        _ => None,
                    },
                }),
            )
        })
        .collect();
    Ok(slot_updates)
}

fn process_response(
    dev: DeviceID,
    txn_id: u16,
    result: Option<qmi::QmiResult>,
    handler: impl FnOnce(Option<&qmi::Error>) -> Result<Vec<Event>>,
) -> Result<Vec<Event>> {
    let checked_result = check_result(result.as_ref());
    let (events, res_error) = match checked_result {
        Ok(_) => (handler(None), None),
        Err(err) => (handler(Some(&err)), Some(err)),
    };
    let (events_ok, error) = match events {
        Ok(ok) => (Some(ok), res_error),
        Err(err) => (None, Some(err)),
    };
    let action_result = if txn_id >= 256 {
        vec![Event::DeviceError(
            dev,
            format!("unexpected txn_id above 255: {txn_id}"),
        )]
    } else {
        vec![Event::ActionComplete(
            txn_id as u8,
            match error {
                None => Ok(()),
                Some(e) => Err(ActionError::from_qmi(e)),
            },
        )]
    };
    Ok([events_ok, Some(action_result)]
        .into_iter()
        .flatten()
        .flatten()
        .collect())
}

fn process_uim_resp(dev: DeviceID, txn_id: u16, msg: uim::Resp) -> Result<Vec<Event>> {
    debug!("The message is a response: {:#?}", msg);
    match msg {
        uim::Resp::GetCardStatus {
            result,
            card_status,
        } => process_response(dev.clone(), txn_id, result, |_| match card_status {
            Some(cs) => process_card_status(&dev, cs),
            None => Err(qmi::Error::Message(String::from(
                "No extended card status found",
            ))),
        }),
        uim::Resp::VerifyPin { result, .. } => process_response(dev, txn_id, result, |_| {
            Ok(vec![Event::Action(Action::QmiReloadCardStatus, None)])
        }),
        uim::Resp::UnblockPin { result, .. } => process_response(dev, txn_id, result, |_| {
            Ok(vec![Event::Action(Action::QmiReloadCardStatus, None)])
        }),
        _ => Ok(vec![]),
    }
}

fn process_uim_ind(dev: DeviceID, data: &[u8]) -> Result<Vec<Event>> {
    let (_txn_id, msg) = uim::Ind::from_bytes(data)?;
    debug!("The message is an indication: {:#?}", msg);
    match msg {
        uim::Ind::CardStatus { card_status } => match card_status {
            Some(cs) => process_card_status(&dev, cs),
            None => Err(qmi::Error::Message(String::from(
                "No extended card status found",
            ))),
        },
    }
}

fn process_uim_msg(dev: DeviceID, data: &[u8]) -> Result<Vec<Event>> {
    match uim::Resp::from_bytes(data) {
        Ok((txn_id, resp)) => process_uim_resp(dev, txn_id, resp),
        Err(qmi::Error::UnexpectedType) => process_uim_ind(dev, data),
        Err(err) => Err(err),
    }
}

pub fn process_msg(dev: DeviceID, service: QmiService, data: &[u8]) -> Result<Vec<Event>> {
    debug!("{:#?} message on {:#?}", service, dev);
    match service {
        QmiService::UIM => process_uim_msg(dev, data),
        _ => Ok(vec![]),
    }
}

pub fn session_from_slot(slot: usize) -> Result<uim::SessionType> {
    match slot {
        0 => Ok(uim::SessionType::CardSlot1),
        1 => Ok(uim::SessionType::CardSlot2),
        2 => Ok(uim::SessionType::CardSlot3),
        3 => Ok(uim::SessionType::CardSlot4),
        4 => Ok(uim::SessionType::CardSlot5),
        _ => Err(qmi::Error::Message(String::from("Slot index out of range"))),
    }
}

pub fn unlock_card(slot: usize, code_kind: &CodeKind, code: &str) -> Result<uim::Req> {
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

pub fn unblock_card(slot: usize, code_kind: &CodeKind, puk: &str, new: &str) -> Result<uim::Req> {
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

pub fn process_action(txn: &Txn) -> std::result::Result<Vec<(QmiService, Vec<u8>)>, ActionError> {
    let Txn(txn_id, act) = txn;
    let (service, result) = match act {
        Action::QmiReloadCardStatus => (
            QmiService::UIM,
            uim::Req::GetCardStatus { extended: Some(1) }.to_bytes(*txn_id as u16),
        ),
        Action::UnlockCard {
            slot,
            code_kind,
            code,
        } => (
            QmiService::UIM,
            unlock_card(slot.slot, code_kind, code).and_then(|m| m.to_bytes(*txn_id as u16)),
        ),
        Action::UnblockCard {
            slot,
            code_kind,
            puk,
            new_code,
        } => (
            QmiService::UIM,
            unblock_card(slot.slot, code_kind, puk, new_code)
                .and_then(|m| m.to_bytes(*txn_id as u16)),
        ),
        other => {
            debug!("action not implemented: {:#?}", other);
            return Ok(vec![]);
        }
    };
    match result {
        Ok(msg) => Ok(vec![(service, msg)]),
        Err(e) => Err(ActionError::Other(e.to_string())),
    }
}
