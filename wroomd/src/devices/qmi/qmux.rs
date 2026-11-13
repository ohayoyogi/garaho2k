//! QMI over QMUX: a control character device such as /dev/wwan0qmi0 (rpmsg_wwan_ctrl).
//!
//! Some modems (MSM8909 with older firmware) only expose a few services (DMS, DPM) as
//! QRTR servers; NAS, UIM, Voice and WMS are reachable only through the QMUX control
//! channel that a DPM client maps. The QRTR device sends the services it has no QRTR
//! server for over this channel instead.
//!
//! QMUX frame: 0x01, length (u16, the frame without the 0x01), flags (u8), service (u8),
//! client ID (u8), then the service message. Service messages are the same as over QRTR;
//! CTL (service 0) messages have a one-byte transaction ID. Client IDs are per service
//! and are allocated with CTL Get Client ID.

use super::services::QmiService;
use super::Client;
use crate::devices::ActionError;
use futures::channel::{mpsc, oneshot};
use futures::stream::StreamExt;
use log::{debug, error, trace, warn};
use std::collections::HashMap;
use std::fs::File;
use std::io::{self, Read, Write};
use std::os::unix::fs::OpenOptionsExt;
use std::sync::{Arc, Mutex};
use tokio::io::unix::AsyncFd;

const CTL_GET_CLIENT_ID: u16 = 0x0022;
const CTL_RELEASE_CLIENT_ID: u16 = 0x0023;
const CTL_SYNC: u16 = 0x0027;
const BROADCAST: u8 = 0xff;

pub(super) enum QmuxCmd {
    Send {
        client: Client,
        service: QmiService,
        data: Vec<u8>,
        done: oneshot::Sender<Result<(), ActionError>>,
    },
    Close(Client),
}

/// A message from the modem for a service other than CTL.
pub(super) struct QmuxMessage {
    pub client: Client,
    pub service: QmiService,
    pub data: Vec<u8>,
}

#[derive(Default)]
struct Shared {
    /// (service, client ID) -> wroomd client
    clients: HashMap<(u8, u8), Client>,
    /// CTL transaction ID -> waiting request
    ctl_waiting: HashMap<u8, oneshot::Sender<Vec<u8>>>,
}

/// O_NONBLOCK on Linux (std has no constant for it; libc is not a dependency).
const O_NONBLOCK: i32 = 0o4000;

struct Port {
    fd: AsyncFd<File>,
    shared: Mutex<Shared>,
}

fn open(path: &str) -> io::Result<File> {
    std::fs::OpenOptions::new()
        .read(true)
        .write(true)
        .custom_flags(O_NONBLOCK)
        .open(path)
}

impl Port {
    async fn write(&self, frame: &[u8]) -> io::Result<()> {
        loop {
            let mut guard = self.fd.writable().await?;
            match guard.try_io(|fd| (&*fd.get_ref()).write(frame)) {
                Ok(Ok(n)) if n == frame.len() => return Ok(()),
                Ok(Ok(n)) => {
                    return Err(io::Error::new(
                        io::ErrorKind::WriteZero,
                        format!("short QMUX write: {n} of {}", frame.len()),
                    ))
                }
                Ok(Err(e)) => return Err(e),
                Err(_would_block) => continue,
            }
        }
    }

    /// One read is one QMUX frame (the rpmsg channel keeps message boundaries).
    async fn read(&self) -> io::Result<Vec<u8>> {
        loop {
            let mut guard = self.fd.readable().await?;
            match guard.try_io(|fd| {
                let mut buf = vec![0u8; 8192];
                match (&*fd.get_ref()).read(&mut buf)? {
                    0 => Err(io::Error::new(io::ErrorKind::UnexpectedEof, "QMUX port closed")),
                    n => {
                        buf.truncate(n);
                        Ok(buf)
                    }
                }
            }) {
                Ok(result) => return result,
                Err(_would_block) => continue,
            }
        }
    }
}

fn frame(service: u8, cid: u8, sdu: &[u8]) -> Vec<u8> {
    let len = (sdu.len() + 5) as u16;
    let mut f = Vec::with_capacity(sdu.len() + 6);
    f.push(0x01);
    f.extend_from_slice(&len.to_le_bytes());
    f.push(0x00); // sent by the control point
    f.push(service);
    f.push(cid);
    f.extend_from_slice(sdu);
    f
}

fn tlv(t: u8, v: &[u8]) -> Vec<u8> {
    let mut out = vec![t];
    out.extend_from_slice(&(v.len() as u16).to_le_bytes());
    out.extend_from_slice(v);
    out
}

/// The value of TLV `t` in a CTL message body (after the 6-byte CTL header).
fn ctl_tlv(sdu: &[u8], t: u8) -> Option<&[u8]> {
    let mut i = 6;
    while i + 3 <= sdu.len() {
        let ty = sdu[i];
        let len = u16::from_le_bytes([sdu[i + 1], sdu[i + 2]]) as usize;
        let end = i + 3 + len;
        if end > sdu.len() {
            return None;
        }
        if ty == t {
            return Some(&sdu[i + 3..end]);
        }
        i = end;
    }
    None
}

struct Session {
    port: Arc<Port>,
    /// (service, wroomd client) -> client ID
    cids: HashMap<(u8, Client), u8>,
    ctl_txn: u8,
}

impl Session {
    /// One CTL request and its response body.
    async fn ctl(&mut self, msg_id: u16, tlvs: &[u8]) -> Result<Vec<u8>, ActionError> {
        self.ctl_txn = self.ctl_txn.wrapping_add(1).max(1);
        let txn = self.ctl_txn;
        let mut sdu = vec![0x00, txn];
        sdu.extend_from_slice(&msg_id.to_le_bytes());
        sdu.extend_from_slice(&(tlvs.len() as u16).to_le_bytes());
        sdu.extend_from_slice(tlvs);
        let (tx, rx) = oneshot::channel();
        self.port.shared.lock().unwrap().ctl_waiting.insert(txn, tx);
        self.port.write(&frame(0, 0, &sdu)).await?;
        let resp = tokio::time::timeout(std::time::Duration::from_secs(10), rx)
            .await
            .map_err(|_| ActionError::Other(format!("QMUX CTL 0x{msg_id:04x} timed out")))?
            .map_err(|_| ActionError::Other(String::from("QMUX port closed")))?;
        match ctl_tlv(&resp, 0x02) {
            Some(r) if r.len() >= 4 && r[0] == 0 && r[1] == 0 => Ok(resp),
            Some(r) if r.len() >= 4 => Err(ActionError::Other(format!(
                "QMUX CTL 0x{msg_id:04x} failed: error {}",
                u16::from_le_bytes([r[2], r[3]])
            ))),
            _ => Err(ActionError::Other(format!(
                "QMUX CTL 0x{msg_id:04x}: no result"
            ))),
        }
    }

    async fn client_id(&mut self, service: QmiService, client: Client) -> Result<u8, ActionError> {
        let svc = service as u32 as u8;
        if let Some(cid) = self.cids.get(&(svc, client)) {
            return Ok(*cid);
        }
        let resp = self.ctl(CTL_GET_CLIENT_ID, &tlv(0x01, &[svc])).await?;
        let cid = match ctl_tlv(&resp, 0x01) {
            Some(v) if v.len() >= 2 && v[0] == svc => v[1],
            _ => return Err(ActionError::Other(String::from("QMUX: no client ID"))),
        };
        debug!("QMUX: client {cid} for {service:?} ({client:?})");
        self.cids.insert((svc, client), cid);
        self.port
            .shared
            .lock()
            .unwrap()
            .clients
            .insert((svc, cid), client);
        Ok(cid)
    }

    async fn close(&mut self, client: Client) {
        let gone: Vec<(u8, u8)> = self
            .cids
            .iter()
            .filter(|((_, c), _)| *c == client)
            .map(|((svc, _), cid)| (*svc, *cid))
            .collect();
        for (svc, cid) in gone {
            self.cids.remove(&(svc, client));
            self.port.shared.lock().unwrap().clients.remove(&(svc, cid));
            if let Err(e) = self.ctl(CTL_RELEASE_CLIENT_ID, &tlv(0x01, &[svc, cid])).await {
                warn!("QMUX: releasing client {cid} of service {svc}: {e}");
            }
        }
    }

    async fn handle(&mut self, cmd: QmuxCmd) {
        match cmd {
            QmuxCmd::Send {
                client,
                service,
                data,
                done,
            } => {
                let result = match self.client_id(service, client).await {
                    Ok(cid) => self
                        .port
                        .write(&frame(service as u32 as u8, cid, &data))
                        .await
                        .map_err(ActionError::from),
                    Err(e) => Err(e),
                };
                let _ = done.send(result);
            }
            QmuxCmd::Close(client) => self.close(client).await,
        }
    }
}

/// Dispatch frames until the port fails.
async fn read_loop(port: Arc<Port>, messages: mpsc::UnboundedSender<QmuxMessage>) -> io::Error {
    loop {
        let f = match port.read().await {
            Ok(f) => f,
            Err(e) => return e,
        };
        if f.len() < 6 || f[0] != 0x01 {
            warn!("QMUX: ignoring a malformed frame ({} bytes)", f.len());
            continue;
        }
        let (svc, cid, sdu) = (f[4], f[5], &f[6..]);
        trace!("QMUX < service {svc} client {cid}: {sdu:02x?}");
        if svc == 0 {
            // CTL: [flags, txn, msg id, len, TLVs]
            if sdu.len() >= 2 {
                let waiting = port.shared.lock().unwrap().ctl_waiting.remove(&sdu[1]);
                if let Some(tx) = waiting {
                    let _ = tx.send(sdu.to_vec());
                }
            }
            continue;
        }
        let service: QmiService = match qmi::struct_from_bytes(&(svc as u32).to_le_bytes()) {
            Ok(s) => s,
            Err(_) => continue,
        };
        let client = {
            let shared = port.shared.lock().unwrap();
            if cid == BROADCAST {
                // A broadcast indication: the primary subscription's client, or any.
                let mut of_service = shared
                    .clients
                    .iter()
                    .filter(|((s, _), _)| *s == svc)
                    .map(|(_, c)| *c);
                let all: Vec<Client> = of_service.by_ref().collect();
                all.iter()
                    .copied()
                    .find(|c| *c == Client::Subs(0))
                    .or(all.first().copied())
            } else {
                shared.clients.get(&(svc, cid)).copied()
            }
        };
        match client {
            Some(client) => {
                let _ = messages.unbounded_send(QmuxMessage {
                    client,
                    service,
                    data: sdu.to_vec(),
                });
            }
            None => trace!("QMUX: no client for service {svc} client {cid}"),
        }
    }
}

/// Open the port and serve commands until it fails (the modem restarted, say).
/// `ready` gets the command sender once the port is open and synchronized.
pub(super) async fn run(
    path: &str,
    ready: impl FnOnce(mpsc::UnboundedSender<QmuxCmd>),
    messages: mpsc::UnboundedSender<QmuxMessage>,
) -> io::Result<()> {
    let port = Arc::new(Port {
        fd: AsyncFd::new(open(path)?)?,
        shared: Mutex::new(Shared::default()),
    });
    let mut reader = Box::pin(read_loop(port.clone(), messages));
    let mut session = Session {
        port: port.clone(),
        cids: HashMap::new(),
        ctl_txn: 0,
    };
    // Release the client IDs earlier users (qmicli, a crashed wroomd) left allocated.
    {
        let sync = session.ctl(CTL_SYNC, &[]);
        tokio::pin!(sync);
        tokio::select! {
            r = &mut sync => if let Err(e) = r { warn!("QMUX: sync: {e}") },
            e = &mut reader => return Err(e),
        }
    }
    debug!("QMUX: {path} open");
    let (tx, mut rx) = mpsc::unbounded::<QmuxCmd>();
    ready(tx);
    loop {
        tokio::select! {
            cmd = rx.next() => match cmd {
                Some(cmd) => {
                    let work = session.handle(cmd);
                    tokio::pin!(work);
                    tokio::select! {
                        _ = &mut work => (),
                        e = &mut reader => return Err(e),
                    }
                }
                None => return Ok(()),
            },
            e = &mut reader => {
                error!("QMUX: {path}: {e}");
                return Err(e);
            }
        }
    }
}
