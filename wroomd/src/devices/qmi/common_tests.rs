use super::*;
use crate::context::{spawn_context, Event, ResultSender, StateContext};
use crate::devices::DeviceHandle;
use futures::channel::mpsc;
use futures::future::BoxFuture;
use std::collections::VecDeque;
use std::sync::{Arc, Mutex};
use std::time::Duration;

#[derive(Default)]
struct Modem {
    nas_indications: Vec<(Client, u8, u8, u8)>,
    nas_queries: usize,
    lists: VecDeque<wds::Resp>,
    sms_errors: VecDeque<u16>,
    sms_requests: Vec<(Option<u8>, Vec<u8>)>,
    list_requests: usize,
    ignore_list: bool,
    settings_requests: usize,
    port_requests: usize,
    settings_error: bool,
    publish_error: bool,
    networks: HashMap<DataNetworkID, DataNetworkStatus>,
    updates: usize,
}

#[derive(Clone)]
struct Device {
    state: StateContext<super::super::State>,
    modem: Arc<Mutex<Modem>>,
}

fn result(error: u16) -> Option<qmi::QmiResult> {
    Some(qmi::QmiResult { result: u16::from(error != 0), error })
}

fn profiles(error: u16, ids: Option<&[u8]>) -> wds::Resp {
    wds::Resp::GetProfileList {
        result: result(error),
        profile_list: ids.map(|ids| ids.iter().map(|id| wds::Profile {
            id: wds::ProfileId { ty: wds::ProfileType::_3GPP, index: *id },
            name: String::new(),
        }).collect()),
        err_code: None,
    }
}

impl Device {
    fn new() -> Self {
        let (actions, mut action_rx) = mpsc::unbounded::<(Action, Option<ResultSender>)>();
        let (events, mut event_rx) = mpsc::unbounded();
        let device = Device {
            state: spawn_context(super::super::State::default(), actions, events),
            modem: Arc::new(Mutex::new(Modem::default())),
        };
        let device2 = device.clone();
        tokio::spawn(async move {
            while let Some((act, done)) = action_rx.next().await {
                let device = device2.clone();
                tokio::spawn(async move {
                    let outcome = device.action(act).await;
                    if let Some(done) = done {
                        let _ = done.send(outcome);
                    }
                });
            }
        });
        let modem = device.modem.clone();
        tokio::spawn(async move {
            while let Some(event) = event_rx.next().await {
                match event {
                    Event::UpdateNet(id, update, done) => {
                        let mut modem = modem.lock().unwrap();
                        let outcome = if std::mem::take(&mut modem.publish_error) {
                            Err(ActionError::Other(String::from("テスト用の作成失敗")))
                        } else {
                            let net = update(modem.networks.get(&id).unwrap_or(&DataNetworkStatus::default()));
                            modem.networks.insert(id, net);
                            modem.updates += 1;
                            Ok(())
                        };
                        let _ = done.send(outcome);
                    }
                    Event::UpdateSlot(_, _, done) => { let _ = done.send(Ok(())); }
                    _ => panic!("unexpected event"),
                }
            }
        });
        device
    }

    async fn map_slot(&self) {
        self.state.with(|state| {
            state.session_slots = vec![Some(0)];
            state.slot_sessions = vec![Some(0)];
        }).await.unwrap();
    }

    fn boxed(&self) -> BoxDevice { Box::new(self.clone()) }
}

impl DeviceHandle for Device {
    fn action(self, act: Action) -> BoxFuture<'static, Result<(), ActionError>> {
        Box::pin(action(Box::new(self), DeviceID::QRTR, act))
    }
}

impl QmiDevice for Device {
    fn close(&self, _cid: Client) -> BoxFuture<'_, ()> { Box::pin(async {}) }

    fn state(&self) -> &StateContext<super::super::State> { &self.state }

    fn send_msg(&self, cid: Client, service: QmiService, data: Vec<u8>)
        -> BoxFuture<'_, Result<(), ActionError>>
    {
        Box::pin(async move {
            if service == QmiService::NAS {
                let (txn, request) = nas::Req::from_bytes(&data)?;
                let error = {
                    let mut modem = self.modem.lock().unwrap();
                    match request {
                        nas::Req::RegisterIndications { serving_system_events, signal_info, current_plmn_name, .. } => {
                            modem.nas_indications.push((cid, serving_system_events.unwrap(), signal_info.unwrap(), current_plmn_name.unwrap()));
                            0
                        }
                        nas::Req::BindSubscription { subscription: Some(Subscription::Tertiary) } => 3,
                        nas::Req::BindSubscription { .. } => 0,
                        _ => { modem.nas_queries += 1; 0 }
                    }
                };
                let device = self.clone();
                tokio::spawn(async move {
                    tokio::task::yield_now().await;
                    process_response(&device.boxed(), txn, result(error)).await.unwrap();
                });
                return Ok(());
            }
            if service == QmiService::WMS {
                let (txn, request) = wms::Req::from_bytes(&data)?;
                let error = {
                    let mut modem = self.modem.lock().unwrap();
                    match request {
                        wms::Req::RawSend { message, sms_on_ims } => modem.sms_requests.push((sms_on_ims, message.unwrap().data)),
                        _ => panic!("unexpected WMS request"),
                    }
                    modem.sms_errors.pop_front().unwrap_or(0)
                };
                let device = self.clone();
                tokio::spawn(async move {
                    tokio::task::yield_now().await;
                    let response = wms::Resp::RawSend { result: result(error), message_id: Some(7),
                        cause: if error == 54 { Some(wms::CauseInfo { rp: 111, tp: 255 }) } else { None }, delivery_failure: None };
                    process_wms_msg(device.boxed(), DeviceID::QRTR, cid, &response.to_bytes(txn).unwrap()).await.unwrap();
                });
                return Ok(());
            }
            let (txn, reply) = match service {
                QmiService::WDS => {
                    let (txn, req) = wds::Req::from_bytes(&data)?;
                    let mut modem = self.modem.lock().unwrap();
                    let reply = match req {
                        wds::Req::GetProfileList { .. } => {
                            modem.list_requests += 1;
                            if std::mem::take(&mut modem.ignore_list) {
                                return Ok(());
                            }
                            modem.lists.pop_front().unwrap_or_else(|| profiles(0, Some(&[1])))
                        }
                        wds::Req::GetProfileSettings { .. } => {
                            modem.settings_requests += 1;
                            wds::Resp::GetProfileSettings {
                                result: result(if std::mem::take(&mut modem.settings_error) { 16 } else { 0 }),
                                apn_name: Some(qmi::Unprefixed(String::from("test"))),
                                err_code: None,
                            }
                        }
                        wds::Req::BindSubscription { subscription } => wds::Resp::BindSubscription {
                            result: result(if matches!(subscription, Some(wds::Subscription::Primary)) { 0 } else { 3 }),
                        },
                        _ => panic!("unexpected request: {req:?}"),
                    };
                    (txn, Some(reply))
                }
                QmiService::DPM => {
                    self.modem.lock().unwrap().port_requests += 1;
                    (dpm::Req::from_bytes(&data)?.0, None)
                }
                _ => panic!("unexpected service: {service:?}"),
            };
            let device = self.clone();
            tokio::spawn(async move {
                // Let transaction register its completion before delivering the reply.
                tokio::task::yield_now().await;
                if let Some(reply) = reply {
                    process_wds_resp(device.boxed(), DeviceID::QRTR, cid, txn, reply).await.unwrap();
                } else {
                    process_response(&device.boxed(), txn, result(0)).await.unwrap();
                }
            });
            Ok(())
        })
    }
}

#[tokio::test(flavor = "current_thread")]
async fn late_profiles_recover_once_and_survive_reinitialization() {
    let device = Device::new();
    let ctx = device.boxed();
    // Profiles may arrive before UIM has supplied the subscription-to-slot mapping.
    assert!(matches!(reload_profiles(&ctx, 0).await, Err(ActionError::NotMapped)));
    device.map_slot().await;
    device.modem.lock().unwrap().lists.extend([
        profiles(0, Some(&[])), profiles(16, Some(&[1])), profiles(0, Some(&[1, 1])),
    ]);
    let (first, second) = tokio::time::timeout(Duration::from_secs(20),
        futures::future::join(recover_networks(&ctx, 0), recover_networks(&ctx, 0))
    ).await.unwrap();
    first.unwrap();
    second.unwrap();
    {
        let modem = device.modem.lock().unwrap();
        assert_eq!(modem.list_requests, 4);
        assert_eq!(modem.settings_requests, 1);
        assert_eq!(modem.networks.len(), 1);
        assert_eq!(modem.updates, 1);
    }
    recover_networks(&ctx, 0).await.unwrap();
    assert_eq!(device.modem.lock().unwrap().list_requests, 4);
    device.modem.lock().unwrap().networks.values_mut().next().unwrap().state_ipv4 = DataNetworkState::Active;
    // A modem restart must refresh settings and reopen managed DPM ports, while
    // reusing the D-Bus object and preserving the reported data call state.
    action(device.boxed(), DeviceID::QRTR, Action::QmiInitService(QmiService::WDS)).await.unwrap();
    let modem = device.modem.lock().unwrap();
    assert_eq!(modem.list_requests, 5);
    assert_eq!(modem.settings_requests, 2);
    assert_eq!(modem.networks.len(), 1);
    assert_eq!(modem.networks.values().next().unwrap().state_ipv4, DataNetworkState::Active);
    if mapped_data_port().is_none() {
        assert_eq!(modem.port_requests, 2);
    }
}

#[tokio::test(flavor = "current_thread")]
async fn failed_profiles_and_failed_publication_remain_retryable() {
    let device = Device::new();
    let ctx = device.boxed();
    device.map_slot().await;
    device.modem.lock().unwrap().lists.push_back(profiles(0, None));
    assert!(reload_profiles(&ctx, 0).await.is_err());
    device.modem.lock().unwrap().settings_error = true;
    assert!(matches!(reload_profiles(&ctx, 0).await, Err(ActionError::Qmi(qmi::Error::NotProvisioned))));
    assert!(device.modem.lock().unwrap().networks.is_empty());
    assert!(device.state.with(|state| state.apns.is_empty() && state.ports.is_empty()).await.unwrap());
    device.modem.lock().unwrap().publish_error = true;
    assert!(reload_profiles(&ctx, 0).await.is_err());
    assert!(device.state.with(|state| state.needs_networks(0)).await.unwrap());
    reload_profiles(&ctx, 0).await.unwrap();
    assert!(!device.state.with(|state| state.needs_networks(0)).await.unwrap());
    assert_eq!(device.modem.lock().unwrap().updates, 1);
}

#[tokio::test(flavor = "current_thread")]
async fn registration_schedules_recovery_without_blocking_nas() {
    let device = Device::new();
    device.map_slot().await;
    let ctx = device.boxed();
    update_serving_system(&ctx, SlotID { device: DeviceID::QRTR, slot: 0 },
        Some(nas::ServingSystem {
            registration: nas::RegistrationState::Registered,
            cs_attach: nas::AttachState::Detached,
            ps_attach: nas::AttachState::Attached,
            selected_network: nas::Network::Unknown,
            radio_interfaces: vec![],
        }), None, None,
    ).await.unwrap();
    tokio::time::timeout(Duration::from_secs(5), async {
        while device.state.with(|state| state.needs_networks(0)).await.unwrap() {
            tokio::task::yield_now().await;
        }
    }).await.unwrap();
    assert_eq!(device.modem.lock().unwrap().updates, 1);
}

fn card_status(state: uim::AppState) -> uim::CardStatus {
    let pin = uim::PinInfo { state: uim::PinState::Verified, retries: 3, puk_retries: 10 };
    uim::CardStatus {
        index_gw: vec![uim::AppIndex { application: 0, slot: 0 }],
        index_1x: vec![],
        cards: vec![uim::CardInfo {
            state: uim::CardState::Present,
            upin: pin.clone(),
            error: uim::CardError::Unknown,
            applications: vec![uim::AppInfo {
                ty: uim::AppType::USIM,
                state,
                perso_state: uim::PersoState::Ready,
                perso_features: uim::PersoFeatures::Unknown,
                perso_retries: 0,
                perso_unblock_retries: 0,
                aid: vec![],
                main_pin: uim::MainPinType::PIN1,
                pin1: pin.clone(),
                pin2: pin,
            }],
        }],
    }
}

#[tokio::test(flavor = "current_thread")]
async fn sim_ready_recovers_without_a_new_registration_indication() {
    let device = Device::new();
    let ctx = device.boxed();
    process_card_status(&ctx, DeviceID::QRTR, card_status(uim::AppState::PinRequired)).await.unwrap();
    assert_eq!(device.modem.lock().unwrap().list_requests, 0);
    process_card_status(&ctx, DeviceID::QRTR, card_status(uim::AppState::Ready)).await.unwrap();
    tokio::time::timeout(Duration::from_secs(5), async {
        while device.state.with(|state| state.needs_networks(0)).await.unwrap() {
            tokio::task::yield_now().await;
        }
    }).await.unwrap();
    process_card_status(&ctx, DeviceID::QRTR, card_status(uim::AppState::Ready)).await.unwrap();
    assert_eq!(device.modem.lock().unwrap().list_requests, 1);
    assert_eq!(device.modem.lock().unwrap().updates, 1);
}

#[tokio::test(flavor = "current_thread")]
async fn concurrent_profile_reads_do_not_duplicate_networks() {
    let device = Device::new();
    device.map_slot().await;
    let ctx = device.boxed();
    let (first, second) = futures::future::join(reload_profiles(&ctx, 0), reload_profiles(&ctx, 0)).await;
    first.unwrap();
    second.unwrap();
    assert_eq!(device.modem.lock().unwrap().list_requests, 1);
    assert_eq!(device.modem.lock().unwrap().updates, 1);
    // A removed subscription must not restart the polling loop.
    device.state.with(|state| state.session_slots.clear()).await.unwrap();
    recover_networks(&ctx, 0).await.unwrap();
    assert_eq!(device.modem.lock().unwrap().list_requests, 1);
}

#[tokio::test(flavor = "current_thread")]
async fn secondary_profiles_require_subscription_binding() {
    let device = Device::new();
    device.state.with(|state| {
        state.session_slots = vec![None, Some(1)];
        state.slot_sessions = vec![None, Some(1)];
    }).await.unwrap();
    assert!(reload_profiles(&device.boxed(), 1).await.is_err());
    assert_eq!(device.modem.lock().unwrap().list_requests, 0);
    assert!(device.modem.lock().unwrap().networks.is_empty());
}

#[tokio::test(flavor = "current_thread")]
async fn lost_profile_reply_does_not_block_recovery_after_qmux_disconnect() {
    let device = Device::new();
    device.map_slot().await;
    device.modem.lock().unwrap().ignore_list = true;
    let pending = tokio::spawn(device.clone().action(Action::QmiRecoverNetworks(0)));
    tokio::time::timeout(Duration::from_secs(5), async {
        while device.modem.lock().unwrap().list_requests == 0 {
            tokio::task::yield_now().await;
        }
    }).await.unwrap();
    drop_data_calls(device.boxed(), DeviceID::QRTR).await.unwrap();
    tokio::time::timeout(Duration::from_secs(5), recover_networks(&device.boxed(), 0)).await.unwrap().unwrap();
    assert_eq!(device.modem.lock().unwrap().list_requests, 2);
    assert_eq!(device.modem.lock().unwrap().networks.len(), 1);
    pending.abort();
}


#[tokio::test(flavor = "current_thread")]
async fn sms_failure_stops_remaining_parts_without_retry() {
    let device = Device::new();
    device.map_slot().await;
    device.modem.lock().unwrap().sms_errors.extend([0, 54, 0]);
    let pdus = crate::devices::sms::encode_submit("090-0000-0001", &"あ".repeat(135), 42).unwrap();
    let outcome = device.clone().action(Action::SendMessage {
        slot: SlotID { device: DeviceID::QRTR, slot: 0 }, pdus,
    }).await.unwrap_err().to_string();
    assert!(outcome.contains("1/3"), "{outcome}");
    assert!(outcome.contains("QMI 54") && outcome.contains("111") && outcome.contains("255"), "{outcome}");
    tokio::time::sleep(Duration::from_millis(30)).await;
    assert_eq!(device.modem.lock().unwrap().sms_requests.len(), 2);
}

#[tokio::test(flavor = "current_thread")]
async fn sms_success_sends_each_part_once() {
    let device = Device::new();
    device.map_slot().await;
    let pdus = crate::devices::sms::encode_submit("090-0000-0001", &"あ".repeat(135), 42).unwrap();
    device.clone().action(Action::SendMessage {
        slot: SlotID { device: DeviceID::QRTR, slot: 0 }, pdus: pdus.clone(),
    }).await.unwrap();
    let modem = device.modem.lock().unwrap();
    assert_eq!(modem.sms_requests.len(), 3);
    for (request, tpdu) in modem.sms_requests.iter().zip(pdus) {
        assert_eq!(request.0, Some(1));
        assert_eq!(request.1[0], 0);
        assert_eq!(request.1[1..], tpdu);
    }
}

#[tokio::test(flavor = "current_thread")]
async fn nas_power_save_survives_reinitialization_per_slot() {
    let device = Device::new();
    device.state.with(|state| {
        state.session_slots = vec![Some(1), Some(0)];
        state.slot_sessions = vec![Some(1), Some(0)];
    }).await.unwrap();
    let slot = |slot| SlotID { device: DeviceID::QRTR, slot };
    let set = |slot, on| Action::SetPowerSave { slot, on };
    let init = || Action::QmiInitService(QmiService::NAS);
    action(device.boxed(), DeviceID::QRTR, init()).await.unwrap();
    action(device.boxed(), DeviceID::QRTR, set(slot(0), true)).await.unwrap();
    action(device.boxed(), DeviceID::QRTR, init()).await.unwrap();
    assert_eq!(&device.modem.lock().unwrap().nas_indications[..], &[
        (Client::Subs(0), 1, 1, 1), (Client::Subs(1), 1, 1, 1),
        (Client::Subs(1), 0, 0, 0),
        (Client::Subs(0), 1, 1, 1), (Client::Subs(1), 0, 0, 0),
    ]);
    let queries = device.modem.lock().unwrap().nas_queries;
    action(device.boxed(), DeviceID::QRTR, set(slot(0), false)).await.unwrap();
    assert_eq!(device.modem.lock().unwrap().nas_queries, queries + 4);
    action(device.boxed(), DeviceID::QRTR, set(slot(1), true)).await.unwrap();
    action(device.boxed(), DeviceID::QRTR, init()).await.unwrap();
    assert_eq!(&device.modem.lock().unwrap().nas_indications[5..], &[
        (Client::Subs(1), 1, 1, 1), (Client::Subs(0), 0, 0, 0),
        (Client::Subs(0), 0, 0, 0), (Client::Subs(1), 1, 1, 1),
    ]);
    action(device.boxed(), DeviceID::QRTR, set(slot(1), false)).await.unwrap();
    action(device.boxed(), DeviceID::QRTR, init()).await.unwrap();
    let modem = device.modem.lock().unwrap();
    assert_eq!(&modem.nas_indications[modem.nas_indications.len()-2..], &[
        (Client::Subs(0), 1, 1, 1), (Client::Subs(1), 1, 1, 1),
    ]);
}
