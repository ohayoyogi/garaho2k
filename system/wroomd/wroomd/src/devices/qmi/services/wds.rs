use qmi::{QmiEnum, QmiMessage, QmiResult, QmiStruct, Unprefixed};

#[derive(Clone, Debug, QmiEnum)]
#[repr(u8)]
pub enum ProfileType {
    _3GPP = 0,
    _3GPP2 = 1,
    EPC = 2,
}

#[derive(Clone, Copy, Debug, QmiEnum)]
#[repr(u32)]
pub enum Subscription {
    Primary = 1,
    Secondary = 2,
    Tertiary = 3,
}

#[derive(Clone, Debug, QmiEnum)]
#[repr(u8)]
pub enum IpFamily {
    Ipv4 = 4,
    Ipv6 = 6,
}

#[derive(Clone, Debug, QmiEnum)]
#[repr(u8)]
pub enum ConnectionStatus {
    Unknown = 0,
    Disconnected = 1,
    Connected = 2,
    Suspended = 3,
    Authenticating = 4,
}

#[derive(Clone, Debug, QmiStruct)]
pub struct ProfileId {
    pub ty: ProfileType,
    pub index: u8,
}

#[derive(Clone, Debug, QmiStruct)]
pub struct Profile {
    pub id: ProfileId,
    pub name: String,
}

#[derive(Clone, Debug, QmiStruct)]
pub struct Ipv4Addr {
    pub _3: u8,
    pub _2: u8,
    pub _1: u8,
    pub _0: u8,
}

#[derive(Clone, Debug, QmiStruct)]
pub struct Ipv6Addr {
    pub _0: u8,
    pub _1: u8,
    pub _2: u8,
    pub _3: u8,
    pub _4: u8,
    pub _5: u8,
    pub _6: u8,
    pub _7: u8,
    pub _8: u8,
    pub _9: u8,
    pub _a: u8,
    pub _b: u8,
    pub _c: u8,
    pub _d: u8,
    pub _e: u8,
    pub _f: u8,
}

#[derive(Clone, Debug, QmiStruct)]
pub struct Ipv6Net {
    pub addr: Ipv6Addr,
    pub prefix_len: u8,
}

#[derive(Clone, Debug, QmiStruct)]
pub struct ConnectionStatusUpdate {
    pub status: ConnectionStatus,
    pub reconfig_required: u8,
}

pub const REQUEST_DNS_ADDRESS: u32 = 1 << 4;
pub const REQUEST_IP_ADDRESS: u32 = 1 << 8;
pub const REQUEST_GATEWAY_INFO: u32 = 1 << 9;

#[derive(Clone, Debug, QmiMessage)]
#[qmi_request]
pub enum Req {
    #[id = 0x03]
    RegisterIndications {
        #[id = 0x12]
        ext_ip_config_change: Option<u8>,
        #[id = 0x19]
        profile_change: Option<u8>,
    },
    #[id = 0x20]
    StartNetwork {
        #[id = 0x14]
        apn: Option<Unprefixed<String>>,
        #[id = 0x31]
        profile_index_3gpp: Option<u8>,
    },
    #[id = 0x2A]
    GetProfileList {
        #[id = 0x10]
        profile_type: Option<ProfileType>,
    },
    #[id = 0x2B]
    GetProfileSettings {
        #[id = 0x01]
        id: Option<ProfileId>,
    },
    #[id = 0x2D]
    GetCurrentSettings {
        #[id = 0x10]
        requested_settings: Option<u32>,
    },
    #[id = 0x4D]
    SetIpFamily {
        #[id = 0x01]
        ip_family: Option<IpFamily>,
    },
    #[id = 0xA2]
    BindMuxDataPort {
        #[id = 0x10]
        ep_id: Option<super::EpId>,
        #[id = 0x11]
        mux_id: Option<u8>,
    },
    #[id = 0xAF]
    BindSubscription {
        #[id = 0x01]
        subscription: Option<Subscription>,
    },
}

#[derive(Clone, Debug, QmiMessage)]
#[qmi_response]
pub enum Resp {
    #[id = 0x03]
    RegisterIndications {
        #[id = 0x02]
        result: Option<QmiResult>,
    },
    #[id = 0x20]
    StartNetwork {
        #[id = 0x02]
        result: Option<QmiResult>,
        #[id = 0x01]
        packet_data_handle: Option<u32>,
    },
    #[id = 0x2A]
    GetProfileList {
        #[id = 0x02]
        result: Option<QmiResult>,
        #[id = 0x01]
        profile_list: Option<Vec<Profile>>,
        #[id = 0xE0]
        err_code: Option<u16>,
    },
    #[id = 0x2B]
    GetProfileSettings {
        #[id = 0x02]
        result: Option<QmiResult>,
        #[id = 0x14]
        apn_name: Option<Unprefixed<String>>,
        #[id = 0xE0]
        err_code: Option<u16>,
    },
    #[id = 0x2D]
    GetCurrentSettings {
        #[id = 0x02]
        result: Option<QmiResult>,
        #[id = 0x15]
        dns: Option<Ipv4Addr>,
        #[id = 0x1E]
        ip_addr: Option<Ipv4Addr>,
        #[id = 0x20]
        ip_gateway: Option<Ipv4Addr>,
        #[id = 0x21]
        ip_netmask: Option<Ipv4Addr>,
        #[id = 0x25]
        ipv6_addr: Option<Ipv6Net>,
        #[id = 0x26]
        ipv6_gateway: Option<Ipv6Net>,
    },
    #[id = 0x4D]
    SetIpFamily {
        #[id = 0x02]
        result: Option<QmiResult>,
    },
    #[id = 0xA2]
    BindMuxDataPort {
        #[id = 0x02]
        result: Option<QmiResult>,
    },
    #[id = 0xAF]
    BindSubscription {
        #[id = 0x02]
        result: Option<QmiResult>,
    },
}

#[derive(Clone, Debug, QmiMessage)]
#[qmi_indication]
pub enum Ind {
    #[id = 0x22]
    PacketServiceStatus {
        #[id = 0x01]
        status: Option<ConnectionStatusUpdate>,
        #[id = 0x10]
        end_reason: Option<u16>,
        #[id = 0x12]
        ip_family: Option<IpFamily>,
    },
    #[id = 0x8C]
    ExtIpConfig {
        #[id = 0x10]
        changed_settings: Option<u32>,
    },
}

#[cfg(test)]
mod tests {
    use super::*;
    use super::super::{EpId, EpType};

    fn tlv(t: u8, v: &[u8]) -> Vec<u8> {
        let mut out = vec![t];
        out.extend((v.len() as u16).to_le_bytes());
        out.extend(v);
        out
    }

    fn message(ty: u8, txn: u16, msg: u16, tlvs: &[Vec<u8>]) -> Vec<u8> {
        let body: Vec<u8> = tlvs.concat();
        let mut out = vec![ty];
        out.extend(txn.to_le_bytes());
        out.extend(msg.to_le_bytes());
        out.extend((body.len() as u16).to_le_bytes());
        out.extend(body);
        out
    }

    // The requests a data call on the KYF31 (povo, profile 1 has no APN) was made with.
    #[test]
    fn start_network_with_apn() {
        let req = Req::StartNetwork {
            apn: Some(Unprefixed(String::from("povo.jp"))),
            profile_index_3gpp: Some(1),
        };
        assert_eq!(
            req.to_bytes(7).unwrap(),
            message(0, 7, 0x20, &[tlv(0x14, b"povo.jp"), tlv(0x31, &[1])])
        );
    }

    #[test]
    fn start_network_profile_only() {
        let req = Req::StartNetwork { apn: None, profile_index_3gpp: Some(1) };
        assert_eq!(req.to_bytes(1).unwrap(), message(0, 1, 0x20, &[tlv(0x31, &[1])]));
    }

    #[test]
    fn bind_mux_data_port() {
        let req = Req::BindMuxDataPort {
            ep_id: Some(EpId { ty: EpType::BamDmux, iface: 0 }),
            mux_id: Some(0),
        };
        let mut ep = 5u32.to_le_bytes().to_vec();
        ep.extend(0u32.to_le_bytes());
        assert_eq!(
            req.to_bytes(2).unwrap(),
            message(0, 2, 0xA2, &[tlv(0x10, &ep), tlv(0x11, &[0])])
        );
    }

    #[test]
    fn current_settings_with_dns() {
        let le = |a: [u8; 4]| u32::from_be_bytes(a).to_le_bytes();
        let resp = message(
            2,
            9,
            0x2D,
            &[
                tlv(0x02, &[0, 0, 0, 0]),
                tlv(0x15, &le([10, 0, 0, 53])),
                tlv(0x1E, &le([10, 1, 2, 3])),
                tlv(0x20, &le([10, 1, 2, 4])),
                tlv(0x21, &le([255, 255, 255, 252])),
            ],
        );
        let (txn, msg) = Resp::from_bytes(&resp).unwrap();
        assert_eq!(txn, 9);
        let Resp::GetCurrentSettings { dns, ip_addr, ip_netmask, .. } = msg else {
            panic!("wrong message: {msg:?}");
        };
        let octets = |a: Ipv4Addr| [a._0, a._1, a._2, a._3];
        assert_eq!(dns.map(octets), Some([10, 0, 0, 53]));
        assert_eq!(ip_addr.map(octets), Some([10, 1, 2, 3]));
        assert_eq!(ip_netmask.map(octets), Some([255, 255, 255, 252]));
    }
}
