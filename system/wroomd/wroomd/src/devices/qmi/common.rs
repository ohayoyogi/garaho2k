use super::services::{dms, dpm, nas, uim, voice, wds, wms, EpId, EpType, QmiService, Subscription};
use super::{Client, QmiDevice};
use crate::devices::util::{gsm8_decode, ucs2le_decode};
use crate::devices::{
    Action, ActionError, CallID, CallState, CallStatus, CardStatus, Code, CodeKind, DataConfigIpv4,
    DataConfigIpv6, DataNetworkID, DataNetworkState, DataNetworkStatus, DeviceID, Direction, Lock,
    NetworkState, NetworkStatus, NetworkTechnology, PortID, PortIndex, SlotID, SlotStatus,
};
use futures::stream::{self, StreamExt, TryStreamExt};
use ipnet::{Ipv4Net, Ipv6Net};
use log::{debug, info, warn};
use qmi::{check_result, QmiMessage};
use std::collections::{HashMap, HashSet};
use std::net::{Ipv4Addr, Ipv6Addr};

type BoxDevice = Box<dyn QmiDevice + Sync + Send>;

#[cfg(test)]
#[path = "common_tests.rs"]
mod tests;

/// WROOMD_DATA_PORT: the BAM-DMUX channel that the platform has already mapped to the
/// modem's data port (with a DPM OpenPort that also maps the QMUX control port). Every
/// network then uses that channel, and wroomd does not remap ports itself.
fn mapped_data_port() -> Option<u8> {
    static PORT: std::sync::OnceLock<Option<u8>> = std::sync::OnceLock::new();
    *PORT.get_or_init(|| std::env::var("WROOMD_DATA_PORT").ok()?.trim().parse().ok())
}

/// WROOMD_DEFAULT_APN: the APN to request for a profile that has none (on some modems
/// the default profile is empty and a call on it fails).
fn default_apn() -> Option<String> {
    std::env::var("WROOMD_DEFAULT_APN").ok().filter(|apn| !apn.is_empty())
}

async fn slot_from_client(ctx: &BoxDevice, cid: Client) -> Result<u8, ActionError> {
    let subs = match cid {
        Client::Subs(s) => s,
        _ => panic!("slot_from_client called on non-subscription client"),
    };
    ctx.state()
        .with(move |state| state.session_slots.get(subs as usize).copied())
        .await?
        .flatten()
        .ok_or(ActionError::NotMapped)
}

async fn slot_to_client(ctx: &BoxDevice, slot: u8) -> Result<Client, ActionError> {
    let index = ctx
        .state()
        .with(move |state| state.slot_sessions.get(slot as usize).copied())
        .await?
        .flatten()
        .ok_or(ActionError::NotMapped)?;
    Ok(Client::Subs(index))
}

async fn apply_nas_power_save(ctx: &BoxDevice, subs: u8) -> Result<(), ActionError> {
    let (slot, on) = ctx.state().with(move |state| {
        let slot = state.session_slots.get(subs as usize).copied().flatten();
        (slot, slot.and_then(|slot| state.power_save.get(&slot).copied()).unwrap_or(false))
    }).await?;
    transaction(ctx, Client::Subs(subs), QmiService::NAS, nas_indications(!on)).await?;
    if let Some(slot) = slot {
        info!("NAS power save applied: slot {slot}, on={on}");
    }
    Ok(())
}

/// Readiness can be reported more than once, and before WDS can list profiles.
async fn schedule_network_recovery(ctx: &BoxDevice, slot: u8) -> Result<(), ActionError> {
    let subs = ctx.state()
        .with(move |state| {
            state.slot_sessions.get(slot as usize).copied().flatten()
                .filter(|subs| state.needs_networks(*subs))
        })
        .await?;
    if let Some(subs) = subs {
        let state = ctx.state().clone();
        tokio::spawn(async move {
            if let Err(e) = state.action(Action::QmiRecoverNetworks(subs)).await {
                warn!("recovering data networks of subscription {subs} failed: {e}");
            }
        });
    }
    Ok(())
}

/// How long one profile list read (with the settings of each profile) may take.
const PROFILE_READ_TIMEOUT: std::time::Duration = std::time::Duration::from_secs(15);

async fn reload_profiles(ctx: &BoxDevice, subs: u8) -> Result<(), ActionError> {
    if !ctx.state().with(move |state| state.profile_reads.insert(subs)).await? {
        return Ok(());
    }
    // The modem may never answer a request sent while it was still coming up; give
    // up on it so that the guard is released and recovery can ask again.
    let result = tokio::time::timeout(PROFILE_READ_TIMEOUT, async {
        // Recovery may run before WDS initialization has bound a secondary client.
        // An unbound client would list the primary subscription's profiles instead.
        if subs != 0 {
            let subscription = match subs {
                1 => wds::Subscription::Secondary,
                2 => wds::Subscription::Tertiary,
                _ => return Err(ActionError::NotMapped),
            };
            transaction(ctx, Client::Subs(subs), QmiService::WDS, wds::Req::BindSubscription {
                subscription: Some(subscription),
            }).await?;
        }
        transaction(
            ctx,
            Client::Subs(subs),
            QmiService::WDS,
            wds::Req::GetProfileList { profile_type: Some(wds::ProfileType::_3GPP) },
        ).await
    })
    .await
    .unwrap_or_else(|_| {
        warn!("reading the WDS profiles of subscription {subs} timed out");
        Err(ActionError::Other(String::from("WDS profile list timed out")))
    });
    ctx.state().with(move |state| state.profile_reads.remove(&subs)).await?;
    result
}

async fn recover_networks(ctx: &BoxDevice, subs: u8) -> Result<(), ActionError> {
    let start = ctx.state()
        .with(move |state| {
            state.needs_networks(subs) && state.profile_recovery.insert(subs)
        })
        .await?;
    if !start {
        return Ok(());
    }
    info!("subscription {subs} has no data networks, reading WDS profiles again");
    loop {
        let (mapped, missing) = ctx.state()
            .with(move |state| {
                let mapped = state.session_slots.get(subs as usize).copied().flatten().is_some();
                let missing = state.needs_networks(subs);
                // Clear the guard with the stop decision, so a new readiness event
                // cannot be lost between deciding to stop and releasing the guard.
                if !missing {
                    state.profile_recovery.remove(&subs);
                }
                (mapped, missing)
            })
            .await?;
        if !missing {
            if mapped {
                info!("data networks of subscription {subs} recovered");
            }
            return Ok(());
        }
        if let Err(e) = reload_profiles(ctx, subs).await {
            debug!("reading WDS profiles of subscription {subs} failed, retrying: {e}");
        }
        if ctx.state().with(move |state| state.needs_networks(subs)).await? {
            tokio::time::sleep(std::time::Duration::from_secs(3)).await;
        }
    }
}

async fn unwrap_network_client(
    ctx: &BoxDevice,
    dev: DeviceID,
    cid: Client,
) -> Result<(wds::IpFamily, DataNetworkID, u8), ActionError> {
    let (subs, family, net_id) = match cid {
        Client::Net(subs, net_id) => (subs, wds::IpFamily::Ipv4, net_id),
        Client::Net6(subs, net_id) => (subs, wds::IpFamily::Ipv6, net_id),
        _ => {
            debug!("WDS message for {cid:?}, which has no network");
            return Err(ActionError::NotMapped);
        }
    };
    let (slot, port) = ctx
        .state()
        .with(move |state| {
            let slot = state.session_slots.get(subs as usize).copied().flatten();
            let port = match state.ports.get(&(subs, net_id)) {
                Some(port) => *port,
                None if mapped_data_port().is_some() => {
                    let port = mapped_data_port().unwrap_or_default();
                    state.ports.insert((subs, net_id), port);
                    port
                }
                None => {
                    let port = state.last_used_port + 1;
                    state.ports.insert((subs, net_id), port);
                    state.last_used_port = port;
                    port
                }
            };
            (slot, port)
        })
        .await?;
    Ok((
        family,
        DataNetworkID {
            slot: SlotID {
                device: dev,
                slot: slot.ok_or(ActionError::NotMapped)?,
            },
            network: net_id,
        },
        port,
    ))
}

async fn process_response(
    ctx: &BoxDevice,
    txn_id: u16,
    result: Option<qmi::QmiResult>,
) -> Result<(), ActionError> {
    ctx.state()
        .complete(
            txn_id as u32,
            check_result(result.as_ref()).or_else(|e| match e {
                qmi::Error::NoEffect => Ok(()),
                _ => Err(e.into()),
            }),
        )
        .await
}

async fn process_dms_resp(
    ctx: BoxDevice,
    _dev: DeviceID,
    txn_id: u16,
    msg: dms::Resp,
) -> Result<(), ActionError> {
    debug!("The message is a response: {:#?}", msg);
    match msg {
        dms::Resp::SetOperatingMode { result } => process_response(&ctx, txn_id, result).await,
    }
}

async fn process_dpm_resp(
    ctx: BoxDevice,
    _dev: DeviceID,
    txn_id: u16,
    msg: dpm::Resp,
) -> Result<(), ActionError> {
    debug!("The message is a response: {:#?}", msg);
    match msg {
        dpm::Resp::OpenPort { result } => process_response(&ctx, txn_id, result).await,
    }
}

async fn process_nas_resp(
    ctx: BoxDevice,
    dev: DeviceID,
    cid: Client,
    txn_id: u16,
    msg: nas::Resp,
) -> Result<(), ActionError> {
    debug!("The message is a response: {:#?}", msg);
    match msg {
        nas::Resp::GetServingSystem {
            result,
            serving_system,
            roaming_indicator,
            data_service_cap,
        } => {
            if check_result(result.as_ref()).is_ok() {
                if let Ok(slot) = slot_from_client(&ctx, cid).await {
                    let slot = SlotID { device: dev, slot };
                    update_serving_system(&ctx, slot, serving_system, roaming_indicator, data_service_cap)
                        .await?;
                }
            }
            process_response(&ctx, txn_id, result).await
        }
        nas::Resp::GetSignalInfo {
            result,
            gsm,
            wcdma,
            lte,
        } => {
            if check_result(result.as_ref()).is_ok() {
                if let Ok(slot) = slot_from_client(&ctx, cid).await {
                    let slot = SlotID { device: dev, slot };
                    update_signal(&ctx, slot, gsm, wcdma, lte).await?;
                }
            }
            process_response(&ctx, txn_id, result).await
        }
        nas::Resp::GetHomeNetwork {
            result,
            home_network,
        } => {
            let name = home_network.map(|n| String::from_utf8_lossy(&n.name).trim().to_string());
            if let (true, Some(name)) = (check_result(result.as_ref()).is_ok(), name) {
                if let Ok(slot) = slot_from_client(&ctx, cid).await {
                    // Only until the modem reports the PLMN name, which is more accurate.
                    set_operator(&ctx, SlotID { device: dev, slot }, name, false).await?;
                }
            }
            process_response(&ctx, txn_id, result).await
        }
        nas::Resp::ConfigSignalInfo { result } => process_response(&ctx, txn_id, result).await,
        nas::Resp::RegisterIndications { result } => process_response(&ctx, txn_id, result).await,
        nas::Resp::BindSubscription { result } => process_response(&ctx, txn_id, result).await,
        nas::Resp::SetDualStandbyPreference { result } => {
            process_response(&ctx, txn_id, result).await
        }
        nas::Resp::ConfigurePLMNNameReporting { result } => {
            process_response(&ctx, txn_id, result).await
        }
    }
}

async fn update_serving_system(
    ctx: &BoxDevice,
    slot: SlotID,
    serving_system: Option<nas::ServingSystem>,
    roaming_indicator: Option<nas::RoamingIndicator>,
    data_service_cap: Option<Vec<nas::DataCapability>>,
) -> Result<(), ActionError> {
    let ss = serving_system.ok_or(ActionError::Other(String::from(
        "QMI ServingSystem indication missing serving system",
    )))?;
    use nas::AttachState as AS;
    use nas::DataCapability as DC;
    use nas::RegistrationState as RS;
    // LTE without circuit switching (VoLTE) is attached on PS only.
    let attached = matches!(ss.cs_attach, AS::Attached) || matches!(ss.ps_attach, AS::Attached);
    let new_state = match attached {
        false => NetworkState::Unavailable,
        true => match ss.registration {
            RS::NotRegistered | RS::Unknown => NetworkState::Unavailable,
            RS::Registered => NetworkState::Registered,
            RS::Searching => NetworkState::Searching,
            RS::Denied => NetworkState::Denied,
        },
    };
    let registered = new_state == NetworkState::Registered;
    let slot_id = slot.slot;
    ctx.state()
        .update_slot(slot, move |SlotStatus { card, network }| SlotStatus {
            card: card.clone(),
            network: NetworkStatus {
                signal: network.signal,
                state: new_state,
                technology: match data_service_cap {
                    Some(caps) => match caps.get(0) {
                        Some(cap) => match cap {
                            DC::GPRS => NetworkTechnology::GPRS,
                            DC::EDGE => NetworkTechnology::EDGE,
                            DC::HSDPA => NetworkTechnology::HSDPA,
                            DC::HSUPA => NetworkTechnology::HSUPA,
                            DC::WCDMA => NetworkTechnology::UMTS,
                            DC::GSM => NetworkTechnology::GSM,
                            DC::LTE => NetworkTechnology::LTE,
                            DC::HSDPAPlus => NetworkTechnology::HSPAPlus,
                            DC::DCHSDPAPlus => NetworkTechnology::HSPAPlus,
                            _ => NetworkTechnology::None,
                        },
                        _ => NetworkTechnology::None,
                    },
                    _ => network.technology.clone(),
                },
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
        .await?;
    if registered {
        schedule_network_recovery(ctx, slot_id).await?;
    }
    Ok(())
}

/// Signal strength 0-100 from the best-known radio: LTE RSRP -125 to -80 dBm,
/// otherwise RSSI -110 to -50 dBm.
fn signal_percent(
    gsm: Option<i8>,
    wcdma: Option<nas::WcdmaSignal>,
    lte: Option<nas::LteSignal>,
) -> u8 {
    fn scale(value: i32, low: i32, high: i32) -> u8 {
((value - low) * 100 / (high - low)).clamp(0, 100) as u8
    }
    match (lte, wcdma, gsm) {
(Some(l), _, _) => scale(l.rsrp as i32, -125, -80),
(None, Some(w), _) => scale(w.rssi as i32, -110, -50),
(None, None, Some(g)) => scale(g as i32, -110, -50),
_ => 0,
    }
}

async fn update_signal(
    ctx: &BoxDevice,
    slot: SlotID,
    gsm: Option<i8>,
    wcdma: Option<nas::WcdmaSignal>,
    lte: Option<nas::LteSignal>,
) -> Result<(), ActionError> {
    let signal = signal_percent(gsm, wcdma, lte);
    ctx.state()
        .update_slot(slot, move |SlotStatus { card, network }| SlotStatus {
            card: card.clone(),
            network: NetworkStatus {
                signal,
                ..network.clone()
            },
        })
        .await
}

/// The current state: indications only report changes.
/// The NAS indications wroomd uses; `network` off leaves out the ones that only keep the
/// displayed network state current.
fn nas_indications(network: bool) -> nas::Req {
    let on = Some(network as u8);
    nas::Req::RegisterIndications {
        system_selection_preference: Some(0),
        ddtm_events: Some(0),
        serving_system_events: on,
        dual_standby_preference: Some(0),
        subscription_info: Some(0),
        network_time: Some(0),
        system_info: Some(0),
        signal_info: on,
        error_rate: Some(0),
        hdr_new_uati_assigned: Some(0),
        hdr_session_closed: Some(0),
        managed_roaming: Some(0),
        current_plmn_name: on,
        embms_status: Some(0),
        rf_band_info: Some(0),
        network_reject_info: None,
    }
}

async fn nas_query(ctx: &BoxDevice, cid: Client) {
    let config = nas::Req::ConfigSignalInfo {
        rssi_threshold: Some(vec![-100, -90, -80, -70]),
        rsrp_threshold: Some(vec![-115, -105, -95, -85]),
    };
    for msg in [
        config,
        nas::Req::GetServingSystem {},
        nas::Req::GetSignalInfo {},
        nas::Req::GetHomeNetwork {},
    ] {
        match transaction(ctx, cid, QmiService::NAS, msg).await {
            Ok(_) => (),
            // A subscription without a card (the second slot on a single-SIM phone).
            Err(ActionError::Qmi(qmi::Error::UimUninitialized))
            | Err(ActionError::Qmi(qmi::Error::InformationUnavailable)) => {
                debug!("({cid:?}) NAS query: no information")
            }
            Err(e) => warn!("({cid:?}) NAS query failed: {e}"),
        }
    }
}

async fn process_nas_ind(
    ctx: BoxDevice,
    dev: DeviceID,
    cid: Client,
    data: &[u8],
) -> Result<(), ActionError> {
    let (_txn_id, msg) = nas::Ind::from_bytes(data)?;
    let slot = SlotID {
        device: dev,
        slot: slot_from_client(&ctx, cid).await?,
    };
    debug!("The message is an indication: {:#?}", msg);
    match msg {
        nas::Ind::ServingSystem {
            serving_system,
            roaming_indicator,
            data_service_cap,
            ..
        } => update_serving_system(&ctx, slot, serving_system, roaming_indicator, data_service_cap).await,
        nas::Ind::SignalInfo { gsm, wcdma, lte } => update_signal(&ctx, slot, gsm, wcdma, lte).await,
        nas::Ind::CurrentPLMNName { spn, .. } => {
            let spn = spn.ok_or(ActionError::Other(String::from(
                "QMI PLMN name indication missing SPN",
            )))?;
            let name = match spn.encoding {
                nas::Encoding::GSM8 => gsm8_decode(&spn.name),
                nas::Encoding::UCS2LE => ucs2le_decode(&spn.name),
            };
            set_operator(&ctx, slot, name, true).await
        }
    }
}

/// Set the operator name; unless `replace`, only when none is known yet.
async fn set_operator(
    ctx: &BoxDevice,
    slot: SlotID,
    name: String,
    replace: bool,
) -> Result<(), ActionError> {
    ctx.state()
        .update_slot(slot, move |SlotStatus { card, network }| SlotStatus {
            card: card.clone(),
            network: NetworkStatus {
                signal: network.signal,
                state: network.state.clone(),
                technology: network.technology.clone(),
                operator: if replace || network.operator.is_empty() {
                    name
                } else {
                    network.operator.clone()
                },
                roaming: network.roaming,
            },
        })
        .await
}

pub fn card_status_from_app(card: &uim::CardInfo, priority: u32, app: &uim::AppInfo) -> CardStatus {
    fn code(kind: CodeKind, info: &uim::PinInfo) -> Code {
        Code {
            kind,
            retries: info.retries,
            unblock_retries: info.puk_retries,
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
    ctx: &BoxDevice,
    dev: DeviceID,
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
    let nslots: u8 = cs.cards.len().try_into().expect("too many SIM slots");
    let session_slots: Vec<Option<u8>> = cs
        .index_gw
        .into_iter()
        .map(|sess| {
            if sess.slot < nslots {
                Some(sess.slot)
            } else {
                None
            }
        })
        .collect();
    let slot_sessions: Vec<Option<u8>> = (0..nslots)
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
                        matches!(app.state, uim::AppState::Ready),
                    )
                }),
            _ => None,
        };
        let slot = SlotID {
            device: dev,
            slot: id,
        };
        match new_card_status {
            Some((card, aid, ready)) => (slot, Some(card), Some(aid), ready),
            None => (slot, None, None, false),
        }
    });
    ctx.state()
        .with(move |state| {
            state.session_slots = session_slots;
            state.slot_sessions = slot_sessions;
        })
        .await?;
    stream::iter(slot_updates)
        .map(Ok)
        .try_for_each(|(slot, card, aid, ready)| async move {
            let slot_id = slot.slot;
            ctx.state()
                .update_slot(slot, move |SlotStatus { network, .. }| SlotStatus {
                    card,
                    network: network.clone(),
                })
                .await?;
            ctx.state()
                .with(move |state| {
                    match aid {
                        Some(aid) => state.aids.insert(slot_id, aid),
                        None => state.aids.remove(&slot_id),
                    };
                })
                .await?;
            if ready {
                schedule_network_recovery(ctx, slot_id).await?;
            }
            Ok::<(), ActionError>(())
        })
        .await?;
    Ok(())
}

async fn process_uim_resp(
    ctx: BoxDevice,
    dev: DeviceID,
    txn_id: u16,
    msg: uim::Resp,
) -> Result<(), ActionError> {
    debug!("The message is a response: {:#?}", msg);
    match msg {
        uim::Resp::RegisterEvents { result } => process_response(&ctx, txn_id, result).await,
        uim::Resp::GetCardStatus {
            result,
            card_status,
        } => {
            process_response(&ctx, txn_id, result).await?;
            match card_status {
                Some(cs) => process_card_status(&ctx, dev, cs).await,
                None => Err(ActionError::Other(String::from(
                    "No QMI extended card status found",
                ))),
            }
        }
        uim::Resp::VerifyPin { result, .. } => {
            process_response(&ctx, txn_id, result).await?;
            ctx.state().action(Action::QmiReloadCardStatus).await
        }
        uim::Resp::UnblockPin { result, .. } => {
            process_response(&ctx, txn_id, result).await?;
            ctx.state().action(Action::QmiReloadCardStatus).await
        }
        uim::Resp::ChangeProvisioningSession { result } => {
            process_response(&ctx, txn_id, result).await
        }
    }
}

async fn process_uim_ind(ctx: BoxDevice, dev: DeviceID, data: &[u8]) -> Result<(), ActionError> {
    let (_txn_id, msg) = uim::Ind::from_bytes(data)?;
    debug!("The message is an indication: {:#?}", msg);
    match msg {
        uim::Ind::CardStatus { card_status } => match card_status {
            Some(cs) => process_card_status(&ctx, dev, cs).await,
            None => Err(ActionError::Other(String::from(
                "No QMI extended card status found",
            ))),
        },
    }
}

async fn process_call_status(
    ctx: &BoxDevice,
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
            call: info.id,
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
                    ctx.state()
                        .update_call(call, move |CallStatus { number, .. }| CallStatus {
                            number: match new_number {
                                Some(n) => n,
                                None => number.clone(),
                            },
                            direction,
                            state,
                        })
                        .await
                }
                None => ctx.state().remove_call(call).await,
            }
        })
        .await?;
    Ok(())
}

async fn process_voice_resp(
    ctx: BoxDevice,
    _dev: DeviceID,
    txn_id: u16,
    msg: voice::Resp,
) -> Result<(), ActionError> {
    debug!("The message is a response: {:#?}", msg);
    match msg {
        voice::Resp::RegisterIndications { result } => process_response(&ctx, txn_id, result).await,
        voice::Resp::DialCall { result, .. } => process_response(&ctx, txn_id, result).await,
        voice::Resp::EndCall { result, .. } => process_response(&ctx, txn_id, result).await,
        voice::Resp::AnswerCall { result, .. } => process_response(&ctx, txn_id, result).await,
        voice::Resp::BindSubscription { result } => process_response(&ctx, txn_id, result).await,
    }
}

async fn process_voice_ind(
    ctx: BoxDevice,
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
                    &ctx,
                    &SlotID {
                        device: dev,
                        slot: slot_from_client(&ctx, cid).await?,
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

fn build_ipv4_addr(a: wds::Ipv4Addr) -> Ipv4Addr {
    Ipv4Addr::new(a._0, a._1, a._2, a._3)
}

fn build_ipv6_addr(a: wds::Ipv6Addr) -> Ipv6Addr {
    Ipv6Addr::new(
        (a._0 as u16) << 8 | (a._1 as u16),
        (a._2 as u16) << 8 | (a._3 as u16),
        (a._4 as u16) << 8 | (a._5 as u16),
        (a._6 as u16) << 8 | (a._7 as u16),
        (a._8 as u16) << 8 | (a._9 as u16),
        (a._a as u16) << 8 | (a._b as u16),
        (a._c as u16) << 8 | (a._d as u16),
        (a._e as u16) << 8 | (a._f as u16),
    )
}

fn build_ipv4_net(a: wds::Ipv4Addr, m: wds::Ipv4Addr) -> Option<Ipv4Net> {
    Ipv4Net::with_netmask(build_ipv4_addr(a), build_ipv4_addr(m)).ok()
}

fn build_ipv6_net(n: wds::Ipv6Net) -> Option<Ipv6Net> {
    Ipv6Net::new(build_ipv6_addr(n.addr), n.prefix_len).ok()
}

async fn process_wds_resp(
    ctx: BoxDevice,
    dev: DeviceID,
    cid: Client,
    txn_id: u16,
    msg: wds::Resp,
) -> Result<(), ActionError> {
    debug!("The message is a response: {:#?}", msg);
    match msg {
        wds::Resp::RegisterIndications { result } => process_response(&ctx, txn_id, result).await,
        wds::Resp::StartNetwork { result, .. } => process_response(&ctx, txn_id, result).await,
        wds::Resp::GetProfileList {
            result,
            profile_list,
            ..
        } => {
            // Complete only after publishing the networks, so missing slot mappings
            // and failed profile settings reach the caller. An empty list is retried
            // by recovery while the slot still has no networks.
            let loaded = async {
                check_result(result.as_ref())?;
                let subs = match cid {
                    Client::Subs(s) => s,
                    Client::Net(s, _) => s,
                    Client::Net6(s, _) => s,
                };
                let profiles = profile_list.ok_or(ActionError::Other(String::from(
                    "QMI WDS response has no profile list",
                )))?;
                slot_from_client(&ctx, Client::Subs(subs)).await?;
                let mut seen = HashSet::new();
                for profile in profiles {
                    if seen.insert(profile.id.index) {
                        ctx.state().action(Action::QmiReloadNetwork(subs, profile.id.index)).await?;
                    }
                }
                Ok(())
            }.await;
            ctx.state().complete(txn_id as u32, loaded).await
        }
        wds::Resp::GetProfileSettings {
            result, apn_name, ..
        } => {
            let loaded = async {
                check_result(result.as_ref())?;
                let (_, net_id, port) = unwrap_network_client(&ctx, dev, cid).await?;
                if let (Client::Net(subs, id) | Client::Net6(subs, id), Some(qmi::Unprefixed(name))) =
                    (cid, &apn_name)
                {
                    let (key, name) = ((subs, id), name.clone());
                    ctx.state().with(move |state| state.apns.insert(key, name)).await?;
                }
                // This only works on platforms with bam-dmux.
                // TODO: support QMAP for use on newer platforms
                if mapped_data_port().is_none() {
                    transaction(
                        &ctx,
                        Client::Subs(0), // the client doesn't matter here
                        QmiService::DPM,
                        dpm::Req::OpenPort {
                            control_ports: None,
                            hardware_data_ports: Some(vec![dpm::HardwareDataPort {
                                ep_id: EpId {
                                    ty: EpType::BamDmux,
                                    iface: port as u32,
                                },
                                rx_ep: port as u32,
                                tx_ep: port as u32,
                            }]),
                            software_data_ports: None,
                        },
                    )
                    .await?;
                }
                ctx.state()
                    .update_net(net_id.clone(), |net| DataNetworkStatus {
                        apn: match apn_name {
                            Some(qmi::Unprefixed(name)) => name,
                            None => net.apn.clone(),
                        },
                        state_ipv4: net.state_ipv4.clone(),
                        state_ipv6: net.state_ipv6.clone(),
                        config_ipv4: net.config_ipv4.clone(),
                        config_ipv6: net.config_ipv6.clone(),
                    })
                    .await?;
                ctx.state().with(move |state| state.networks.insert(net_id)).await?;
                Ok(())
            }.await;
            ctx.state().complete(txn_id as u32, loaded).await
        }
        wds::Resp::GetCurrentSettings {
            result,
            dns,
            ip_addr,
            ip_gateway,
            ip_netmask,
            ipv6_addr,
            ipv6_gateway,
        } => {
            process_response(&ctx, txn_id, result).await?;
            let (net_id, ipv4, ipv6) = match unwrap_network_client(&ctx, dev, cid).await? {
                (wds::IpFamily::Ipv4, net, port) => (
                    net,
                    Some(DataConfigIpv4 {
                        ifname: None,
                        port: Some(PortID {
                            device: dev,
                            port: PortIndex::Mux(port),
                        }),
                        addr: match (ip_addr, ip_netmask) {
                            (Some(a), Some(m)) => build_ipv4_net(a, m),
                            _ => None,
                        },
                        gateway: ip_gateway.map(build_ipv4_addr),
                        dns: dns.map(build_ipv4_addr),
                    }),
                    None,
                ),
                (wds::IpFamily::Ipv6, net, port) => (
                    net,
                    None,
                    Some(DataConfigIpv6 {
                        ifname: None,
                        port: Some(PortID {
                            device: dev,
                            port: PortIndex::Mux(port),
                        }),
                        addr: ipv6_addr.and_then(build_ipv6_net),
                        gateway: ipv6_gateway.map(|n| n.addr).map(build_ipv6_addr),
                        dns: None,
                    }),
                ),
            };
            ctx.state()
                .update_net(net_id, |net| DataNetworkStatus {
                    apn: net.apn.clone(),
                    state_ipv4: net.state_ipv4.clone(),
                    state_ipv6: net.state_ipv6.clone(),
                    config_ipv4: match ipv4 {
                        Some(new_conf) => new_conf,
                        None => net.config_ipv4.clone(),
                    },
                    config_ipv6: match ipv6 {
                        Some(new_conf) => new_conf,
                        None => net.config_ipv6.clone(),
                    },
                })
                .await
        }
        wds::Resp::SetIpFamily { result } => process_response(&ctx, txn_id, result).await,
        wds::Resp::BindMuxDataPort { result } => process_response(&ctx, txn_id, result).await,
        wds::Resp::BindSubscription { result } => process_response(&ctx, txn_id, result).await,
    }
}

fn network_state_from_status(st: wds::ConnectionStatusUpdate) -> DataNetworkState {
    use wds::ConnectionStatus::*;
    match st.status {
        Unknown | Disconnected => DataNetworkState::Idle,
        Connected => DataNetworkState::Active,
        Suspended => DataNetworkState::Paused,
        Authenticating => DataNetworkState::Configuring,
    }
}

async fn process_wds_ind(
    ctx: BoxDevice,
    dev: DeviceID,
    cid: Client,
    data: &[u8],
) -> Result<(), ActionError> {
    let (_txn_id, msg) = wds::Ind::from_bytes(data)?;
    debug!("The message is an indication: {:#?}", msg);
    // The subscription's own WDS client (profile list, broadcasts) has no network.
    if !matches!(cid, Client::Net(_, _) | Client::Net6(_, _)) {
        return Ok(());
    }
    let started = ctx.state().with(move |state| state.started.contains(&cid)).await?;
    if let wds::Ind::PacketServiceStatus {
        status: Some(st), ..
    } = msg
    {
        // All networks hear about the one data call: only the network that started it
        // takes it up, while an end of the call is news to any of them.
        let idle = network_state_from_status(st.clone()) == DataNetworkState::Idle;
        if !started && !idle {
            return Ok(());
        }
        if idle {
            ctx.state().with(move |state| state.started.remove(&cid)).await?;
        }
        match unwrap_network_client(&ctx, dev, cid).await? {
            (wds::IpFamily::Ipv4, id, _) => {
                ctx.state()
                    .update_net(id, move |net| DataNetworkStatus {
                        state_ipv4: network_state_from_status(st),
                        ..net.clone()
                    })
                    .await?
            }
            (wds::IpFamily::Ipv6, id, _) => {
                ctx.state()
                    .update_net(id, move |net| DataNetworkStatus {
                        state_ipv6: network_state_from_status(st),
                        ..net.clone()
                    })
                    .await?
            }
        }
    }
    if !started {
        return Ok(());
    }
    ctx.state().action(Action::QmiReloadIpConfig(cid)).await
}

/// The QMUX port went away with a modem restart: the data calls it carried are gone,
/// and no indication says so. Report them ended, as an end of the call would.
pub(super) async fn drop_data_calls(ctx: BoxDevice, dev: DeviceID) -> Result<(), ActionError> {
    let started: Vec<Client> = ctx
        .state()
        .with(|state| {
            state.reset_discovery();
            state.started.drain().collect()
        })
        .await?;
    for cid in started {
        match unwrap_network_client(&ctx, dev, cid).await {
            Ok((wds::IpFamily::Ipv4, id, _)) => {
                ctx.state()
                    .update_net(id, move |net| DataNetworkStatus {
                        state_ipv4: DataNetworkState::Idle,
                        ..net.clone()
                    })
                    .await?
            }
            Ok((wds::IpFamily::Ipv6, id, _)) => {
                ctx.state()
                    .update_net(id, move |net| DataNetworkStatus {
                        state_ipv6: DataNetworkState::Idle,
                        ..net.clone()
                    })
                    .await?
            }
            Err(e) => warn!("cannot end data call of {cid:?}: {e}"),
        }
        info!("data call of {cid:?} ended with the QMUX port");
    }
    Ok(())
}

async fn process_dms_msg(
    ctx: BoxDevice,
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

async fn process_dpm_msg(
    ctx: BoxDevice,
    dev: DeviceID,
    _cid: Client,
    data: &[u8],
) -> Result<(), ActionError> {
    match dpm::Resp::from_bytes(data) {
        Ok((txn_id, resp)) => process_dpm_resp(ctx, dev, txn_id, resp).await,
        // Err(qmi::Error::UnexpectedType) => process_dpm_ind(ctx, dev, data).await,
        Err(err) => Err(err.into()),
    }
}

async fn process_nas_msg(
    ctx: BoxDevice,
    dev: DeviceID,
    cid: Client,
    data: &[u8],
) -> Result<(), ActionError> {
    match nas::Resp::from_bytes(data) {
        Ok((txn_id, resp)) => process_nas_resp(ctx, dev, cid, txn_id, resp).await,
        Err(qmi::Error::UnexpectedType) => process_nas_ind(ctx, dev, cid, data).await,
        Err(err) => Err(err.into()),
    }
}

async fn process_uim_msg(
    ctx: BoxDevice,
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
    ctx: BoxDevice,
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

async fn process_wds_msg(
    ctx: BoxDevice,
    dev: DeviceID,
    cid: Client,
    data: &[u8],
) -> Result<(), ActionError> {
    match wds::Resp::from_bytes(data) {
        Ok((txn_id, resp)) => process_wds_resp(ctx, dev, cid, txn_id, resp).await,
        Err(qmi::Error::UnexpectedType) => process_wds_ind(ctx, dev, cid, data).await,
        Err(err) => Err(err.into()),
    }
}

async fn process_wms_msg(
    ctx: BoxDevice,
    dev: DeviceID,
    cid: Client,
    data: &[u8],
) -> Result<(), ActionError> {
    match wms::Resp::from_bytes(data) {
        Ok((txn_id, resp)) => {
            debug!("The message is a response: {:#?}", resp);
            match resp {
                wms::Resp::RawSend { result, message_id, cause, delivery_failure } => {
                    let outcome = match check_result(result.as_ref()) {
                        Ok(()) => { info!("SMS Raw Send QMI 0, message_id={message_id:?}"); Ok(()) },
                        Err(error) => Err(ActionError::Other(format!(
                            "QMI {} ({error}); RP={:?}; TP={:?}; delivery={delivery_failure:?}",
                            result.as_ref().map(|r| r.error).unwrap_or(0xffff),
                            cause.as_ref().map(|c| c.rp), cause.as_ref().map(|c| c.tp)))),
                    };
                    ctx.state().complete(txn_id as u32, outcome).await
                }
                wms::Resp::SetEventReport { result } => process_response(&ctx, txn_id, result).await,
                wms::Resp::SendAck { result } => process_response(&ctx, txn_id, result).await,
            }
        }
        Err(qmi::Error::UnexpectedType) => {
            let (_txn_id, ind) = wms::Ind::from_bytes(data)?;
            debug!("The message is an indication: {:#?}", ind);
            let wms::Ind::EventReport {
                mt_message,
                transfer_route,
                sms_on_ims,
            } = ind;
            if let Some(stored) = mt_message {
                // Reading stored messages is not implemented; the routes the modem
                // ships with ("transfer only" for normal classes) do not store them.
                warn!(
                    "SMS stored in storage {} at {}; not read",
                    stored.storage, stored.index
                );
            }
            let Some(m) = transfer_route else {
                return Ok(());
            };
            let slot = SlotID {
                device: dev,
                slot: slot_from_client(&ctx, cid).await.unwrap_or(0),
            };
            let delivered = match crate::devices::sms::decode_deliver(&m.data) {
                Ok(msg) => ctx.state().message(slot, msg).await,
                Err(e) => {
                    // Keep what cannot be decoded rather than lose it.
                    warn!("{e}: {:02x?}", m.data);
                    let raw = crate::devices::sms::Message {
                        text: m.data.iter().map(|b| format!("{b:02x}")).collect(),
                        ..Default::default()
                    };
                    ctx.state().message(slot, raw).await
                }
            };
            if m.ack_indicator != 0 {
                return delivered;
            }
            delivered?;
            transaction(
                &ctx,
                cid,
                QmiService::WMS,
                wms::Req::SendAck {
                    info: Some(wms::AckInfo {
                        transaction_id: m.transaction_id,
                        protocol: 1,
                        success: 1,
                    }),
                    sms_on_ims: sms_on_ims.filter(|ims| *ims != 0),
                },
            )
            .await
        }
        Err(err) => Err(err.into()),
    }
}

pub(super) async fn process_msg(
    ctx: BoxDevice,
    dev: DeviceID,
    cid: Client,
    service: QmiService,
    data: &[u8],
) -> Result<(), ActionError> {
    debug!("{:?} message on {:?}, client {:?}", service, dev, cid);
    match service {
        QmiService::DMS => process_dms_msg(ctx, dev, cid, data).await,
        QmiService::DPM => process_dpm_msg(ctx, dev, cid, data).await,
        QmiService::NAS => process_nas_msg(ctx, dev, cid, data).await,
        QmiService::UIM => process_uim_msg(ctx, dev, cid, data).await,
        QmiService::Voice => process_voice_msg(ctx, dev, cid, data).await,
        QmiService::WDS => process_wds_msg(ctx, dev, cid, data).await,
        QmiService::WMS => process_wms_msg(ctx, dev, cid, data).await,
        _ => Ok(()),
    }
}

fn session_from_slot(slot: u8) -> Result<uim::SessionType, qmi::Error> {
    match slot {
        0 => Ok(uim::SessionType::CardSlot1),
        1 => Ok(uim::SessionType::CardSlot2),
        2 => Ok(uim::SessionType::CardSlot3),
        3 => Ok(uim::SessionType::CardSlot4),
        4 => Ok(uim::SessionType::CardSlot5),
        _ => Err(qmi::Error::Message(String::from("Slot index out of range"))),
    }
}

fn provisioning_session_from_index(i: u8) -> Result<uim::SessionType, qmi::Error> {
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

fn unlock_card(slot: u8, code_kind: &CodeKind, code: &str) -> Result<uim::Req, qmi::Error> {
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

fn unblock_card(
    slot: u8,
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

fn change_provisioning_session(index: u8, slot: u8, aid: &[u8]) -> Result<uim::Req, qmi::Error> {
    Ok(uim::Req::ChangeProvisioningSession {
        session_change: Some(uim::SessionChange {
            session: provisioning_session_from_index(index)?,
            activate: 1,
        }),
        application: Some(uim::AppProvisioningInfo {
            slot: slot + 1,
            aid: aid.to_vec(),
        }),
    })
}

fn deactivate_provisioning_session(index: u8) -> Result<uim::Req, qmi::Error> {
    Ok(uim::Req::ChangeProvisioningSession {
        session_change: Some(uim::SessionChange {
            session: provisioning_session_from_index(index)?,
            activate: 0,
        }),
        application: None,
    })
}

async fn transaction(
    ctx: &BoxDevice,
    cid: Client,
    service: QmiService,
    msg: impl QmiMessage + Send + std::fmt::Debug + 'static,
) -> Result<(), ActionError> {
    debug!("({:?}) request: {:#?}", cid, msg);
    let txn_id = ctx
        .state()
        .with(|state| {
            let txn_id = state.txn_id;
            state.txn_id += 1;
            txn_id.0
        })
        .await?;
    ctx.send_msg(cid, service, msg.to_bytes(txn_id)?).await?;
    if service == QmiService::NAS {
        // A lost modem response must not hold the NAS power-save lock forever.
        tokio::time::timeout(std::time::Duration::from_secs(15), ctx.state().wait(txn_id as u32))
            .await.map_err(|_| ActionError::Other("NAS response timed out".into()))?
    } else {
        ctx.state().wait(txn_id as u32).await
    }
}

/// Start a data call on a network client. The APN is `apn` if given, else the profile's,
/// else WROOMD_DEFAULT_APN when the profile has none.
async fn start_network(ctx: &BoxDevice, cid: Client, apn: Option<String>) -> Result<(), ActionError> {
    let (subs_index, family, net_id) = match cid {
        Client::Net(subs, net_id) => (subs, wds::IpFamily::Ipv4, net_id),
        Client::Net6(subs, net_id) => (subs, wds::IpFamily::Ipv6, net_id),
        _ => panic!("network request not performed by network client"),
    };
    let subs = match subs_index {
        0 => Ok(wds::Subscription::Primary),
        1 => Ok(wds::Subscription::Secondary),
        2 => Ok(wds::Subscription::Tertiary),
        _ => Err(ActionError::NotMapped),
    }?;
    let (port, profile_apn) = ctx
        .state()
        .with(move |state| {
            let apn = state.apns.get(&(subs_index, net_id)).cloned().unwrap_or_default();
            (state.ports.get(&(subs_index, net_id)).copied(), apn)
        })
        .await?;
    let port = port.ok_or(ActionError::NotMapped)?;
    let apn = apn.or_else(|| if profile_apn.is_empty() { default_apn() } else { None });
    transaction(
        ctx,
        cid,
        QmiService::WDS,
        wds::Req::RegisterIndications {
            ext_ip_config_change: Some(1),
            profile_change: Some(0),
        },
    )
    .await?;
    // This only works on platforms with bam-dmux.
    // TODO: support QMAP for use on newer platforms
    transaction(
        ctx,
        cid,
        QmiService::WDS,
        wds::Req::BindMuxDataPort {
            ep_id: Some(EpId {
                ty: EpType::BamDmux,
                iface: port as u32,
            }),
            mux_id: Some(0),
        },
    )
    .await?;
    transaction(
        ctx,
        cid,
        QmiService::WDS,
        wds::Req::SetIpFamily {
            ip_family: Some(family),
        },
    )
    .await?;
    transaction(
        ctx,
        cid,
        QmiService::WDS,
        wds::Req::BindSubscription {
            subscription: Some(subs),
        },
    )
    .await?;
    ctx.state().with(move |state| state.started.insert(cid)).await?;
    let result = transaction(
        ctx,
        cid,
        QmiService::WDS,
        wds::Req::StartNetwork {
            apn: apn.map(qmi::Unprefixed),
            profile_index_3gpp: Some(net_id),
        },
    )
    .await;
    if result.is_err() {
        ctx.state().with(move |state| state.started.remove(&cid)).await?;
    }
    result
}

pub(super) async fn action(ctx: BoxDevice, _dev: DeviceID, act: Action) -> Result<(), ActionError> {
    let ctx = &ctx;
    match act {
        Action::QmiInitService(service) => match service {
            QmiService::DMS => {
                transaction(
                    ctx,
                    Client::Subs(0),
                    QmiService::DMS,
                    dms::Req::SetOperatingMode {
                        mode: Some(dms::OperatingMode::Online),
                    },
                )
                .await
            }
            QmiService::NAS => {
                let lock = ctx.state().with(|state| state.nas_power_lock.clone()).await?;
                let _guard = lock.lock().await;
                // The order here is important.
                // 1. Initialize client 1.
                apply_nas_power_save(ctx, 0).await?;

                // 2. Try binding the primary subscription.
                //    If this fails, we use the primary client as-is.
                transaction(
                    ctx,
                    Client::Subs(0),
                    QmiService::NAS,
                    nas::Req::BindSubscription {
                        subscription: Some(Subscription::Primary),
                    },
                )
                .await?;
                nas_query(ctx, Client::Subs(0)).await;

                // 3. Try binding the secondary subscription to client 2.
                //    If this fails, the secondary client will **not** be used.
                match transaction(
                    ctx,
                    Client::Subs(1),
                    QmiService::NAS,
                    nas::Req::BindSubscription {
                        subscription: Some(Subscription::Secondary),
                    },
                )
                .await
                {
                    Ok(_) => (),
                    Err(e) => {
                        ctx.close(Client::Subs(1)).await;
                        info!("Secondary subscription unsupported: {e}");
                        return Ok(());
                    }
                }
                // 4. If this succeeds, initialize client 2.
                apply_nas_power_save(ctx, 1).await?;
                nas_query(ctx, Client::Subs(1)).await;

                // 5. Do the same with client 3 and the tertiary subscription.
                //    If this fails, the tertiary client will **not** be used.
                match transaction(
                    ctx,
                    Client::Subs(2),
                    QmiService::NAS,
                    nas::Req::BindSubscription {
                        subscription: Some(Subscription::Tertiary),
                    },
                )
                .await
                {
                    Ok(_) => (),
                    Err(e) => {
                        ctx.close(Client::Subs(2)).await;
                        info!("Tertiary subscription unsupported: {e}");
                        return Ok(());
                    }
                }
                apply_nas_power_save(ctx, 2).await
            }
            QmiService::UIM => {
                transaction(
                    ctx,
                    Client::Subs(0),
                    QmiService::UIM,
                    uim::Req::GetCardStatus { extended: Some(1) },
                )
                .await?;
                transaction(
                    ctx,
                    Client::Subs(0),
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
                transaction(ctx, Client::Subs(0), QmiService::Voice, msg).await?;
                transaction(
                    ctx,
                    Client::Subs(0),
                    QmiService::Voice,
                    voice::Req::BindSubscription {
                        subscription: Some(Subscription::Primary),
                    },
                )
                .await?;
                match transaction(
                    ctx,
                    Client::Subs(1),
                    QmiService::Voice,
                    voice::Req::BindSubscription {
                        subscription: Some(Subscription::Secondary),
                    },
                )
                .await
                {
                    Ok(_) => (),
                    Err(e) => {
                        ctx.close(Client::Subs(1)).await;
                        info!("Secondary subscription unsupported: {e}");
                        return Ok(());
                    }
                }
                let msg3 = msg2.clone();
                transaction(ctx, Client::Subs(1), QmiService::Voice, msg2).await?;
                match transaction(
                    ctx,
                    Client::Subs(2),
                    QmiService::Voice,
                    voice::Req::BindSubscription {
                        subscription: Some(Subscription::Tertiary),
                    },
                )
                .await
                {
                    Ok(_) => (),
                    Err(e) => {
                        ctx.close(Client::Subs(2)).await;
                        info!("Tertiary subscription unsupported: {e}");
                        return Ok(());
                    }
                }
                transaction(ctx, Client::Subs(2), QmiService::Voice, msg3).await
            }
            QmiService::WMS => {
                transaction(
                    ctx,
                    Client::Subs(0),
                    QmiService::WMS,
                    wms::Req::SetEventReport {
                        new_mt_message_indicator: Some(1),
                    },
                )
                .await
            }
            QmiService::WDS => {
                // See comments above for NAS.
                reload_profiles(ctx, 0).await?;
                transaction(
                    ctx,
                    Client::Subs(0),
                    QmiService::WDS,
                    wds::Req::BindSubscription {
                        subscription: Some(wds::Subscription::Primary),
                    },
                )
                .await?;
                match transaction(
                    ctx,
                    Client::Subs(1),
                    QmiService::WDS,
                    wds::Req::BindSubscription {
                        subscription: Some(wds::Subscription::Secondary),
                    },
                )
                .await
                {
                    Ok(_) => (),
                    Err(e) => {
                        ctx.close(Client::Subs(1)).await;
                        info!("Secondary subscription unsupported: {e}");
                        return Ok(());
                    }
                }
                reload_profiles(ctx, 1).await?;
                match transaction(
                    ctx,
                    Client::Subs(2),
                    QmiService::WDS,
                    wds::Req::BindSubscription {
                        subscription: Some(wds::Subscription::Tertiary),
                    },
                )
                .await
                {
                    Ok(_) => (),
                    Err(e) => {
                        ctx.close(Client::Subs(2)).await;
                        info!("Tertiary subscription unsupported: {e}");
                        return Ok(());
                    }
                }
                reload_profiles(ctx, 2).await
            }
            _ => Ok(()),
        },
        Action::QmiReloadCardStatus => {
            transaction(
                ctx,
                Client::Subs(0),
                QmiService::UIM,
                uim::Req::GetCardStatus { extended: Some(1) },
            )
            .await
        }
        Action::QmiRecoverNetworks(subs) => recover_networks(ctx, subs).await,
        Action::QmiReloadNetwork(subs, net_id) => {
            let cid = Client::Net(subs, net_id);
            transaction(
                ctx,
                cid,
                QmiService::WDS,
                wds::Req::GetProfileSettings {
                    id: Some(wds::ProfileId {
                        ty: wds::ProfileType::_3GPP,
                        index: net_id,
                    }),
                },
            )
            .await
        }
        Action::QmiReloadIpConfig(cid) => {
            transaction(
                ctx,
                cid,
                QmiService::WDS,
                wds::Req::GetCurrentSettings {
                    requested_settings: Some(
                        wds::REQUEST_DNS_ADDRESS
                            | wds::REQUEST_IP_ADDRESS
                            | wds::REQUEST_GATEWAY_INFO,
                    ),
                },
            )
            .await
        }
        Action::ActivateCard(this_slot) => {
            let this_slot_id = this_slot.slot;
            let updates: Vec<(u8, u8, Vec<u8>)> = ctx
                .state()
                .with(move |state| {
                    let nsessions: u8 = state
                        .session_slots
                        .len()
                        .try_into()
                        .expect("too many QMI sessions");
                    state
                        .session_slots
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
                        .collect()
                })
                .await?;
            stream::iter(updates)
                .map(Ok)
                .try_for_each(|(index, slot_id, aid)| async move {
                    transaction(
                        ctx,
                        Client::Subs(0),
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
                .state()
                .with(move |state| state.slot_sessions.get(slot_id as usize).copied())
                .await?
                .flatten();
            match index {
                Some(index) => {
                    transaction(
                        ctx,
                        Client::Subs(0),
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
                ctx,
                Client::Subs(0),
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
                ctx,
                Client::Subs(0),
                QmiService::UIM,
                unblock_card(slot.slot, &code_kind, &puk, &new_code)?,
            )
            .await
        }
        Action::SetPowerSave { slot, on } => {
            let lock = ctx.state().with(|state| state.nas_power_lock.clone()).await?;
            let _guard = lock.lock().await;
            ctx.state().with(move |state| state.power_save.insert(slot.slot, on)).await?;
            let cid = slot_to_client(ctx, slot.slot).await?;
            transaction(ctx, cid, QmiService::NAS, nas_indications(!on)).await?;
            if !on {
                nas_query(ctx, cid).await;
            }
            Ok(())
        }
        Action::SendMessage { slot, pdus } => {
            let cid = slot_to_client(ctx, slot.slot).await?;
            let smsc = std::env::var("WROOMD_SMS_SMSC_PREFIX").unwrap_or_else(|_| "1".into());
            let ims = std::env::var("WROOMD_SMS_IMS").unwrap_or_else(|_| "1".into());
            if !matches!(smsc.as_str(), "0" | "1") || !matches!(ims.as_str(), "0" | "1" | "auto") {
                return Err(ActionError::Other("SMS 設定値が不正です".into()));
            }
            let total = pdus.len();
            for (index, mut data) in pdus.into_iter().enumerate() {
                if smsc == "1" { data.insert(0, 0); }
                let outcome = tokio::time::timeout(std::time::Duration::from_secs(60), transaction(
                    ctx, cid, QmiService::WMS, wms::Req::RawSend {
                        message: Some(wms::RawMessage { data }),
                        sms_on_ims: if ims == "auto" { None } else { Some(if ims == "1" { 1 } else { 0 }) },
                    },
                )).await;
                match outcome {
                    Ok(Ok(())) => (),
                    Ok(Err(e)) => return Err(ActionError::Other(format!("{index}/{total}通受付済み; {e}"))),
                    Err(_) => return Err(ActionError::Other(format!("{index}/{total}通受付済み; 次の1通は送信結果不明（60秒経過）"))),
                }
            }
            Ok(())
        }
        Action::Dial { slot, number } => {
            transaction(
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
            let call_id: u8 = call.call;
            transaction(
                ctx,
                slot_to_client(ctx, call.slot.slot).await?,
                QmiService::Voice,
                voice::Req::AnswerCall { id: Some(call_id) },
            )
            .await
        }
        Action::Hangup(call) => {
            let call_id: u8 = call.call;
            transaction(
                ctx,
                slot_to_client(ctx, call.slot.slot).await?,
                QmiService::Voice,
                voice::Req::EndCall { id: Some(call_id) },
            )
            .await
        }
        Action::SetRadioPower { slot, on } => {
            let mode = if on { dms::OperatingMode::Online } else { dms::OperatingMode::LowPower };
            transaction(ctx, Client::Subs(0), QmiService::DMS, dms::Req::SetOperatingMode {
                mode: Some(mode),
            })
            .await?;
            // In power save the modem sends no NAS indications, so the slot would keep
            // showing the network it had: say it is gone, or ask what there is now.
            if on {
                nas_query(ctx, slot_to_client(ctx, slot.slot).await?).await;
                Ok(())
            } else {
                ctx.state()
                    .update_slot(slot, |SlotStatus { card, network }| SlotStatus {
                        card: card.clone(),
                        network: NetworkStatus {
                            signal: 0,
                            state: NetworkState::Unavailable,
                            technology: NetworkTechnology::None,
                            ..network.clone()
                        },
                    })
                    .await
            }
        }
        Action::StartNetwork(net, apn) => {
            let net_id: u8 = net.network;
            let subs = ctx
                .state()
                .with(move |state| state.slot_sessions.get(net.slot.slot as usize).copied())
                .await?
                .flatten()
                .ok_or(ActionError::NotMapped)?;
            let bind_subs = match subs {
                0 => Ok(Subscription::Primary),
                1 => Ok(Subscription::Secondary),
                2 => Ok(Subscription::Tertiary),
                _ => Err(ActionError::NotMapped),
            }?;
            transaction(
                ctx,
                Client::Subs(0),
                QmiService::NAS,
                nas::Req::SetDualStandbyPreference {
                    data_subscription: Some(bind_subs),
                },
            )
            .await?;
            let (r1, r2) = tokio::join!(
                start_network(ctx, Client::Net(subs, net_id), apn.clone()),
                start_network(ctx, Client::Net6(subs, net_id), apn),
            );
            match &r1 {
                Ok(_) => (),
                Err(e) => info!("IPv4 network unavailable: {e}"),
            }
            match &r2 {
                Ok(_) => (),
                Err(e) => info!("IPv6 network unavailable: {e}"),
            }
            r1.or(r2) // one IP family is enough for a successful connection
        }
        Action::StopNetwork(net) => {
            let net_id: u8 = net.network;
            let subs = ctx
                .state()
                .with(move |state| state.slot_sessions.get(net.slot.slot as usize).copied())
                .await?
                .flatten()
                .ok_or(ActionError::NotMapped)?;
            ctx.close(Client::Net(subs, net_id)).await;
            ctx.close(Client::Net6(subs, net_id)).await;
            Ok(())
        }
        _ => {
            debug!("action not implemented: {:?}", act);
            Ok(())
        }
    }
}
