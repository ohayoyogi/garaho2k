use qmi::{Error, QmiMessage, QmiResult, QmiStruct};

/// A message stored on the SIM or in the modem (route "store and notify").
#[derive(Clone, Debug, QmiStruct)]
pub struct MtMessage {
    pub storage: u8,
    pub index: u32,
}

/// A message handed over without storing it (route "transfer only"): it has to be
/// acknowledged, or the network sends it again.
#[derive(Clone, Debug)]
pub struct TransferRouteMessage {
    /// 0: an acknowledgement is required.
    pub ack_indicator: u8,
    pub transaction_id: u32,
    /// 6: GSM/WCDMA point-to-point (an SMS-DELIVER TPDU).
    pub format: u8,
    pub data: Vec<u8>,
}

impl QmiStruct for TransferRouteMessage {
    fn from_bytes(bytes: &[u8]) -> qmi::Result<(Self, &[u8])> {
        if bytes.len() < 8 {
            return Err(Error::Eof);
        }
        let len = u16::from_le_bytes([bytes[6], bytes[7]]) as usize;
        if bytes.len() < 8 + len {
            return Err(Error::Eof);
        }
        Ok((
            TransferRouteMessage {
                ack_indicator: bytes[0],
                transaction_id: u32::from_le_bytes([bytes[1], bytes[2], bytes[3], bytes[4]]),
                format: bytes[5],
                data: bytes[8..8 + len].to_vec(),
            },
            &bytes[8 + len..],
        ))
    }
    fn to_bytes(&self) -> qmi::Result<Vec<u8>> {
        let mut out = vec![self.ack_indicator];
        out.extend_from_slice(&self.transaction_id.to_le_bytes());
        out.push(self.format);
        out.extend_from_slice(&(self.data.len() as u16).to_le_bytes());
        out.extend_from_slice(&self.data);
        Ok(out)
    }
}

#[derive(Clone, Debug, QmiStruct)]
pub struct AckInfo {
    pub transaction_id: u32,
    /// 1: GSM/WCDMA.
    pub protocol: u8,
    pub success: u8,
}

#[derive(Clone, Debug, QmiMessage)]
#[qmi_request]
pub enum Req {
    #[id = 0x01]
    SetEventReport {
        #[id = 0x10]
        new_mt_message_indicator: Option<u8>,
    },
    #[id = 0x37]
    SendAck {
        #[id = 0x01]
        info: Option<AckInfo>,
        #[id = 0x12]
        sms_on_ims: Option<u8>,
    },
}

#[derive(Clone, Debug, QmiMessage)]
#[qmi_response]
pub enum Resp {
    #[id = 0x01]
    SetEventReport {
        #[id = 0x02]
        result: Option<QmiResult>,
    },
    #[id = 0x37]
    SendAck {
        #[id = 0x02]
        result: Option<QmiResult>,
    },
}

#[derive(Clone, Debug, QmiMessage)]
#[qmi_indication]
pub enum Ind {
    #[id = 0x01]
    EventReport {
        #[id = 0x10]
        mt_message: Option<MtMessage>,
        #[id = 0x11]
        transfer_route: Option<TransferRouteMessage>,
        #[id = 0x16]
        sms_on_ims: Option<u8>,
    },
}
