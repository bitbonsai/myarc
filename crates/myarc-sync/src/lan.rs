//! Finds other devices on the local network with small UDP announcements.
//!
//! Every device announces its id, name, system and addresses to a multicast
//! group, and to each subnet's broadcast address for networks that filter
//! multicast. Announcements are unauthenticated hints: they decide who is
//! offered for pairing and where to dial, never who is trusted.

use std::collections::BTreeMap;
use std::io;
use std::net::{Ipv4Addr, SocketAddr, SocketAddrV4};
use std::sync::{Arc, Mutex, MutexGuard, PoisonError};
use std::time::Duration;

use iroh::{Endpoint, EndpointId, RelayUrl, TransportAddr};
use n0_future::task::AbortOnDropHandle;
use netwatch::interfaces::{self, IpNet};
use serde::{Deserialize, Serialize};
use serde_json::Value;
use socket2::{Domain, Protocol, SockRef, Socket, Type};
use tokio::net::UdpSocket;
use tokio::sync::Notify;
use tokio::time::{Instant, sleep_until, timeout};

use crate::node::parse_relay;
use crate::wire::Hello;

pub const DEFAULT_PORT: u16 = 47789;
const GROUP: Ipv4Addr = Ipv4Addr::new(239, 255, 77, 89);
const VERSION: u32 = 1;
const INTERVAL: Duration = Duration::from_secs(3);
/// The first announcements come faster, in case one gets lost.
const FAST_INTERVAL: Duration = Duration::from_millis(500);
const FAST_COUNT: u32 = 3;
/// Shortest pause between announcements, however many devices show up.
const MIN_INTERVAL: Duration = Duration::from_millis(250);
/// How long a silent device stays listed: four missed announcements.
const TTL: Duration = Duration::from_secs(12);
/// Shortest time between two accepted changes of a device's name.
const CHANGE_INTERVAL: Duration = Duration::from_secs(1);
const SEND_TIMEOUT: Duration = Duration::from_millis(100);
const MAX_PACKET_BYTES: usize = 2048;
const MAX_PEERS: usize = 64;
const MAX_ADDRS: usize = 16;
const MAX_RELAY_BYTES: usize = 256;
const MAX_INTERFACES: usize = 16;

#[derive(Serialize, Deserialize)]
struct Beacon {
    v: u32,
    node_id: String,
    name: String,
    os: String,
    addrs: Vec<SocketAddr>,
    /// Where to reach the device if a firewall drops what comes in directly.
    /// Older versions send none. Any value parses, so that a bad one doesn't
    /// hide the device.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    relay_url: Option<Value>,
}

pub struct Peer {
    pub hello: Hello,
    pub addrs: Vec<SocketAddr>,
    pub relay: Option<RelayUrl>,
    seen: Instant,
    changed: Instant,
}

impl Peer {
    /// Every way to reach the device. Dialing tries them all at once.
    pub fn transports(&self) -> impl Iterator<Item = TransportAddr> {
        let relay = self.relay.iter().cloned().map(TransportAddr::Relay);
        relay.chain(self.addrs.iter().copied().map(TransportAddr::Ip))
    }
}

/// Announces this device and listens for others until dropped.
pub struct Lan {
    peers: Arc<Mutex<Peers>>,
    _task: AbortOnDropHandle<()>,
}

impl Lan {
    pub fn start(endpoint: Endpoint, hello: Hello, port: u16, wake: Arc<Notify>) -> Self {
        let peers = Arc::new(Mutex::new(Peers::default()));
        let task = tokio::spawn(run(endpoint, hello, port, peers.clone(), wake));
        Self {
            peers,
            _task: AbortOnDropHandle::new(task),
        }
    }

    pub fn peers(&self) -> MutexGuard<'_, Peers> {
        lock(&self.peers)
    }
}

fn lock(peers: &Mutex<Peers>) -> MutexGuard<'_, Peers> {
    peers.lock().unwrap_or_else(PoisonError::into_inner)
}

#[derive(Default)]
pub struct Peers(pub BTreeMap<EndpointId, Peer>);

#[derive(Debug, PartialEq, Eq)]
enum Heard {
    New,
    Changed,
    Known,
    Ignored,
}

impl Peers {
    /// Takes in a packet, which anyone on the network could have sent.
    fn hear(&mut self, packet: &[u8], me: EndpointId, now: Instant) -> Heard {
        let Some((id, hello, addrs, relay)) = parse(packet).filter(|(id, ..)| *id != me) else {
            return Heard::Ignored;
        };
        if let Some(peer) = self.0.get_mut(&id) {
            let changed = peer.hello.name != hello.name || peer.hello.os != hello.os;
            if changed && now < peer.changed + CHANGE_INTERVAL {
                return Heard::Ignored;
            }
            peer.seen = now;
            peer.addrs = addrs;
            peer.relay = relay;
            if !changed {
                return Heard::Known;
            }
            peer.hello = hello;
            peer.changed = now;
            return Heard::Changed;
        }
        if self.0.len() >= MAX_PEERS {
            return Heard::Ignored;
        }
        let peer = Peer {
            hello,
            addrs,
            relay,
            seen: now,
            changed: now,
        };
        self.0.insert(id, peer);
        Heard::New
    }

    /// Drops silent devices. Returns whether there were any.
    fn expire(&mut self, now: Instant) -> bool {
        let before = self.0.len();
        self.0.retain(|_, peer| now < peer.seen + TTL);
        self.0.len() != before
    }

    fn next_expiry(&self) -> Option<Instant> {
        self.0.values().map(|peer| peer.seen + TTL).min()
    }
}

type Announced = (EndpointId, Hello, Vec<SocketAddr>, Option<RelayUrl>);

fn parse(packet: &[u8]) -> Option<Announced> {
    if packet.len() > MAX_PACKET_BYTES {
        return None;
    }
    let beacon: Beacon = serde_json::from_slice(packet).ok()?;
    if beacon.v != VERSION {
        return None;
    }
    let id = beacon.node_id.parse().ok()?;
    let hello = Hello {
        name: beacon.name,
        os: beacon.os,
    };
    let usable = |addr: &SocketAddr| {
        let ip = addr.ip();
        addr.port() != 0 && !ip.is_unspecified() && !ip.is_multicast()
    };
    let addrs = beacon.addrs.into_iter().filter(usable).take(MAX_ADDRS);
    let relay = beacon.relay_url.as_ref().and_then(usable_relay);
    Some((id, hello.checked()?, addrs.collect(), relay))
}

fn usable_relay(url: &Value) -> Option<RelayUrl> {
    let url = url.as_str()?;
    // The URL parser would skip some control characters.
    let clean = url.len() <= MAX_RELAY_BYTES && !url.chars().any(char::is_control);
    clean.then(|| parse_relay(url).ok())?
}

async fn run(
    endpoint: Endpoint,
    hello: Hello,
    port: u16,
    peers: Arc<Mutex<Peers>>,
    wake: Arc<Notify>,
) {
    let me = endpoint.id();
    let mut socket = None;
    let mut networks = Vec::new();
    let mut count = 0u32;
    let mut announced = Instant::now();
    let mut next = announced;
    // One byte more than allowed, so an overlong packet shows as such.
    let mut buffer = vec![0; MAX_PACKET_BYTES + 1];
    loop {
        let expiry = lock(&peers).next_expiry();
        tokio::select! {
            () = sleep_until(next) => {
                let current = local_networks().await;
                if socket.is_none() || current != networks {
                    // Memberships end with their interface, so join afresh.
                    // Without a network this fails, and the next turn retries.
                    drop(socket.take());
                    networks = current;
                    socket = open(port, &networks).ok();
                }
                if let Some(socket) = &socket {
                    let packet = beacon(&endpoint, &hello);
                    announce(socket, port, &networks, &packet).await;
                }
                count = count.saturating_add(1);
                announced = Instant::now();
                next = announced + if count < FAST_COUNT { FAST_INTERVAL } else { INTERVAL };
            }
            received = receive(socket.as_ref(), &mut buffer) => {
                let Ok(len) = received else {
                    socket = None;
                    continue;
                };
                let heard = lock(&peers).hear(&buffer[..len], me, Instant::now());
                if heard == Heard::New {
                    // Answer right away, so the newcomer needn't wait its turn.
                    next = next.min(announced + MIN_INTERVAL);
                }
                if matches!(heard, Heard::New | Heard::Changed) {
                    wake.notify_one();
                }
            }
            () = sleep_until(expiry.unwrap_or(next)), if expiry.is_some() => {
                if lock(&peers).expire(Instant::now()) {
                    wake.notify_one();
                }
            }
        }
    }
}

async fn receive(socket: Option<&UdpSocket>, buffer: &mut [u8]) -> io::Result<usize> {
    match socket {
        Some(socket) => Ok(socket.recv_from(buffer).await?.0),
        None => std::future::pending().await,
    }
}

/// IPv4 addresses of this machine and the broadcast addresses next to them.
async fn local_networks() -> Vec<(Ipv4Addr, Option<Ipv4Addr>)> {
    let state = interfaces::State::new().await;
    let mut networks: Vec<_> = state
        .interfaces
        .values()
        .filter(|interface| interface.is_up())
        .flat_map(interfaces::Interface::addrs)
        .filter_map(|net| match net {
            IpNet::V4(net) => {
                let broadcast = (net.prefix_len() < 31).then(|| net.broadcast());
                Some((net.addr(), broadcast))
            }
            IpNet::V6 { .. } => None,
        })
        .collect();
    networks.sort();
    networks.dedup();
    networks.truncate(MAX_INTERFACES);
    networks
}

/// Opens a socket that shares its port with other instances on this machine.
fn open(port: u16, networks: &[(Ipv4Addr, Option<Ipv4Addr>)]) -> io::Result<UdpSocket> {
    let socket = Socket::new(Domain::IPV4, Type::DGRAM, Some(Protocol::UDP))?;
    socket.set_reuse_address(true)?;
    socket.set_reuse_port(true)?;
    socket.set_broadcast(true)?;
    socket.set_multicast_loop_v4(true)?;
    socket.set_multicast_ttl_v4(1)?;
    socket.set_nonblocking(true)?;
    socket.bind(&SocketAddrV4::new(Ipv4Addr::UNSPECIFIED, port).into())?;
    for (address, _) in networks {
        // Tunnels often can't do multicast, which leaves the other networks.
        socket.join_multicast_v4(&GROUP, address).ok();
    }
    UdpSocket::from_std(socket.into())
}

fn beacon(endpoint: &Endpoint, hello: &Hello) -> Vec<u8> {
    let addr = endpoint.addr();
    let mut addrs: Vec<_> = addr.ip_addrs().copied().collect();
    // IPv4 first, because that is where the announcement is heard.
    addrs.sort_by_key(SocketAddr::is_ipv6);
    addrs.truncate(MAX_ADDRS);
    let beacon = Beacon {
        v: VERSION,
        node_id: endpoint.id().to_string(),
        name: hello.name.clone(),
        os: hello.os.clone(),
        addrs,
        relay_url: addr.relay_urls().next().map(|url| url.as_str().into()),
    };
    serde_json::to_vec(&beacon).unwrap_or_default()
}

async fn announce(
    socket: &UdpSocket,
    port: u16,
    networks: &[(Ipv4Addr, Option<Ipv4Addr>)],
    packet: &[u8],
) {
    for (address, broadcast) in networks {
        let send = async |to: Ipv4Addr| {
            // One unreachable network must not hold up the others.
            timeout(SEND_TIMEOUT, socket.send_to(packet, (to, port)))
                .await
                .ok();
        };
        if SockRef::from(socket).set_multicast_if_v4(address).is_ok() {
            send(GROUP).await;
        }
        if let Some(broadcast) = broadcast {
            send(*broadcast).await;
        }
    }
}

#[cfg(test)]
mod tests {
    use iroh::endpoint::presets;
    use iroh::{RelayMode, SecretKey};
    use serde_json::json;

    use super::*;

    fn id(seed: u8) -> EndpointId {
        SecretKey::from_bytes(&[seed; 32]).public()
    }

    fn packet(seed: u8, name: &str) -> Value {
        json!({
            "v": 1,
            "node_id": id(seed).to_string(),
            "name": name,
            "os": "linux",
            "addrs": ["192.168.1.2:5", "0.0.0.0:5", "239.1.1.1:5", "10.0.0.1:0"],
        })
    }

    #[test]
    fn malformed_packets_are_ignored() {
        let mut peers = Peers::default();
        let now = Instant::now();
        let mut hear = |packet: &[u8]| peers.hear(packet, id(1), now);
        let with = |key: &str, value: Value| {
            let mut packet = packet(2, "x1");
            packet[key] = value;
            packet.to_string().into_bytes()
        };
        for bad in [
            Vec::new(),
            b"\xff\x00".to_vec(),
            b"[[[[[[".to_vec(),
            "[".repeat(MAX_PACKET_BYTES).into_bytes(),
            with("v", json!(2)),
            with("node_id", json!("nobody")),
            with("name", json!(" \u{7} ")),
            with("name", json!("x".repeat(MAX_PACKET_BYTES))),
            with("os", json!("beos")),
            with("addrs", json!(["localhost:1"])),
            packet(1, "myself").to_string().into_bytes(),
        ] {
            assert_eq!(hear(&bad), Heard::Ignored);
        }
        assert_eq!(hear(&with("extra", json!(1))), Heard::New);
        let peer = &peers.0[&id(2)];
        assert_eq!(peer.addrs, ["192.168.1.2:5".parse().unwrap()]);
        assert_eq!(peer.hello.name, "x1");
    }

    #[test]
    fn relays_are_optional_and_checked() {
        let mut peers = Peers::default();
        let mut hear = |relay: Option<Value>| {
            let mut packet = packet(2, "x1");
            if let Some(relay) = relay {
                packet["relay_url"] = relay;
            }
            let packet = packet.to_string();
            let heard = peers.hear(packet.as_bytes(), id(1), Instant::now());
            assert!(matches!(heard, Heard::New | Heard::Known), "{packet}");
            let peer = &peers.0[&id(2)];
            assert_eq!(peer.addrs.len(), 1);
            assert_eq!(
                peer.transports().count(),
                1 + usize::from(peer.relay.is_some())
            );
            peer.relay.clone()
        };
        // Devices of an older version don't name one.
        assert_eq!(hear(None), None);
        for good in ["https://euc1-1.relay.example./", "http://10.0.0.1:3340/"] {
            assert_eq!(hear(Some(json!(good))), Some(good.parse().unwrap()));
        }
        let long = format!("https://relay.example/{}", "x".repeat(MAX_RELAY_BYTES));
        for bad in [
            json!(""),
            json!("relay.example"),
            json!("ftp://relay.example"),
            json!("file:///etc/passwd"),
            json!("https://relay.\u{7}example"),
            json!("https://relay.\nexample"),
            json!("https://"),
            json!(long),
            json!(7),
            json!(null),
            json!(["https://relay.example"]),
            json!({"url": {}}),
        ] {
            assert_eq!(hear(Some(bad.clone())), None, "{bad}");
        }
    }

    #[tokio::test]
    async fn announcements_can_be_read_back() {
        let hello = Hello {
            name: "x1".into(),
            os: "linux".into(),
        };
        // The URL counts from the start, whether or not the relay answers.
        let relay: RelayUrl = "http://127.0.0.1:9".parse().unwrap();
        for relay in [None, Some(relay)] {
            let mode = match &relay {
                Some(relay) => RelayMode::custom([relay.clone()]),
                None => RelayMode::Disabled,
            };
            let builder = Endpoint::builder(presets::Minimal).relay_mode(mode);
            let endpoint = builder.bind().await.unwrap();
            let packet = beacon(&endpoint, &hello);
            let text = String::from_utf8(packet.clone()).unwrap();
            let announced = endpoint.addr().relay_urls().next().cloned();
            assert_eq!(text.contains("relay_url"), announced.is_some());
            let (id, heard, _, parsed) = parse(&packet).unwrap();
            assert_eq!((id, heard.name.as_str()), (endpoint.id(), "x1"));
            assert_eq!(parsed, announced);
            endpoint.close().await;
        }
    }

    #[test]
    fn peers_expire_and_are_bounded() {
        let mut peers = Peers::default();
        let start = Instant::now();
        let hear = |peers: &mut Peers, seed: u8, name: &str, now| {
            peers.hear(packet(seed, name).to_string().as_bytes(), id(1), now)
        };
        assert_eq!(hear(&mut peers, 2, "a", start), Heard::New);
        assert_eq!(hear(&mut peers, 2, "a", start), Heard::Known);
        // Renames are taken in at a bounded rate.
        assert_eq!(hear(&mut peers, 2, "b", start), Heard::Ignored);
        let later = start + CHANGE_INTERVAL;
        assert_eq!(hear(&mut peers, 2, "b", later), Heard::Changed);
        assert_eq!(peers.next_expiry(), Some(later + TTL));
        assert!(!peers.expire(start + TTL));
        assert!(peers.expire(later + TTL));

        for seed in 2..=(MAX_PEERS as u8 + 1) {
            assert_eq!(hear(&mut peers, seed, "a", start), Heard::New);
        }
        assert_eq!(hear(&mut peers, 200, "a", start), Heard::Ignored);
        assert_eq!(peers.0.len(), MAX_PEERS);
    }
}
