//! What survives a restart, all inside the owner-only data directory.
//!
//! `iroh-docs` and `iroh-blobs` keep the document, its write key, the author key
//! and the content. This module adds the device key and a small `state.json`.

use std::collections::BTreeMap;
use std::fs::{self, File, OpenOptions};
use std::io::{self, Read, Write};
use std::os::unix::fs::{DirBuilderExt, OpenOptionsExt, PermissionsExt};
use std::path::{Path, PathBuf};

use anyhow::{Context, Result, bail};
use iroh::{EndpointAddr, EndpointId, RelayUrl, SecretKey, TransportAddr};
use iroh_docs::NamespaceId;
use serde::{Deserialize, Serialize};

const KEY_FILE: &str = "secret-key";
const STATE_FILE: &str = "state.json";
const MAX_STATE_BYTES: u64 = 256 * 1024;
/// Paired devices whose addresses are remembered.
pub const MAX_PEERS: usize = 32;
/// Addresses remembered per device.
const MAX_ADDRS: usize = 32;

#[derive(Debug, Default, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(default)]
pub struct State {
    /// The active document.
    pub namespace: Option<NamespaceId>,
    /// Devices that share the active document, most recently learned last.
    pub peers: Vec<EndpointAddr>,
    /// UDP ports to bind again, so addresses other devices saved stay valid.
    pub port_v4: u16,
    pub port_v6: u16,
    pub last_sync_ms: u64,
    /// The device whose content replaced that of the others, if one was chosen.
    pub main_device_id: Option<EndpointId>,
    /// The epoch of that choice. A later one replaces it.
    pub main_epoch: u64,
    /// The newest remote write already sent to the browser, by document key.
    pub delivered: BTreeMap<String, Delivered>,
}

/// A write, ordered like the document orders them: by time, then author.
#[derive(Debug, Clone, PartialEq, Eq, PartialOrd, Ord, Serialize, Deserialize)]
pub struct Delivered {
    pub timestamp_us: u64,
    pub author: String,
}

impl State {
    /// Points at another document, or none, and forgets what belonged to the
    /// previous one.
    pub fn switch(&mut self, namespace: Option<NamespaceId>) {
        *self = Self {
            namespace,
            port_v4: self.port_v4,
            port_v6: self.port_v6,
            ..Self::default()
        };
    }

    /// Merges what is known about a device. Fresh IP addresses replace the saved
    /// ones. A saved relay stays when the new information names none, because a
    /// direct connection doesn't report it. A device has one relay at a time, so
    /// only the first one given is kept, and it replaces the saved one.
    pub fn remember(&mut self, id: EndpointId, addrs: impl IntoIterator<Item = TransportAddr>) {
        let mut addrs: Vec<_> = addrs.into_iter().collect();
        let at = self.peers.iter().position(|peer| peer.id == id);
        if let Some(at) = at {
            let known = &self.peers[at].addrs;
            let has_relay = addrs.iter().any(TransportAddr::is_relay);
            let has_ip = addrs.iter().any(TransportAddr::is_ip);
            addrs.extend(
                known
                    .iter()
                    .filter(|addr| (addr.is_relay() && !has_relay) || (addr.is_ip() && !has_ip))
                    .cloned(),
            );
        }
        // Relays first, so the cap never drops them.
        addrs.sort_by_key(|addr| !addr.is_relay());
        let relays = addrs.iter().filter(|addr| addr.is_relay()).count();
        addrs.drain(1.min(relays)..relays);
        addrs.truncate(MAX_ADDRS);
        let peer = EndpointAddr::from_parts(id, addrs);
        match at {
            Some(at) => self.peers[at] = peer,
            None => {
                if self.peers.len() >= MAX_PEERS {
                    self.peers.remove(0);
                }
                self.peers.push(peer);
            }
        }
    }
}

/// Picks the relay to save for a device from all that iroh ever saw it use. Each
/// comes with whether it is in use now.
///
/// The saved one stays while it works, or while none does.
pub fn current_relay(
    saved: Option<&RelayUrl>,
    seen: impl IntoIterator<Item = (RelayUrl, bool)>,
) -> Option<RelayUrl> {
    seen.into_iter()
        .filter(|(relay, in_use)| *in_use || saved.is_none_or(|saved| saved == relay))
        .max_by_key(|(relay, in_use)| (*in_use, saved == Some(relay)))
        .map(|(relay, _)| relay)
}

/// The data directory.
#[derive(Debug, Clone)]
pub struct DataDir(PathBuf);

impl DataDir {
    /// Creates the directory, or tightens an existing one, to mode 0700.
    pub fn open(path: &Path) -> Result<Self> {
        fs::DirBuilder::new()
            .recursive(true)
            .mode(0o700)
            .create(path)
            .context("cannot create the data directory")?;
        fs::set_permissions(path, fs::Permissions::from_mode(0o700))
            .context("cannot restrict the data directory")?;
        Ok(Self(path.to_owned()))
    }

    pub fn path(&self) -> &Path {
        &self.0
    }

    /// Loads this device's key, creating it on first use.
    pub fn secret_key(&self) -> Result<SecretKey> {
        const BAD_KEY: &str = "the device key file is damaged";
        match self
            .read(KEY_FILE, 33)
            .context("cannot read the device key")?
        {
            Some(bytes) => {
                let Ok(bytes) = <[u8; 32]>::try_from(bytes) else {
                    bail!(BAD_KEY);
                };
                Ok(SecretKey::from_bytes(&bytes))
            }
            None => {
                let key = SecretKey::generate();
                self.write(KEY_FILE, &key.to_bytes())
                    .context("cannot save the device key")?;
                Ok(key)
            }
        }
    }

    /// Loads the saved state. A damaged file is an error rather than a fresh
    /// start, which would silently unpair the device.
    pub fn load_state(&self) -> Result<State> {
        let bytes = self
            .read(STATE_FILE, MAX_STATE_BYTES)
            .context("cannot read the sync state")?;
        match bytes {
            Some(bytes) => serde_json::from_slice(&bytes)
                .map_err(|_| anyhow::anyhow!("the sync state file is damaged")),
            None => Ok(State::default()),
        }
    }

    pub fn save_state(&self, state: &State) -> Result<()> {
        let bytes = serde_json::to_vec(state).context("cannot encode the sync state")?;
        self.write(STATE_FILE, &bytes)
            .context("cannot save the sync state")
    }

    fn read(&self, name: &str, max: u64) -> io::Result<Option<Vec<u8>>> {
        let file = match File::open(self.0.join(name)) {
            Ok(file) => file,
            Err(err) if err.kind() == io::ErrorKind::NotFound => return Ok(None),
            Err(err) => return Err(err),
        };
        let mut bytes = Vec::new();
        file.take(max + 1).read_to_end(&mut bytes)?;
        if bytes.len() as u64 > max {
            return Err(io::Error::new(io::ErrorKind::InvalidData, "file too large"));
        }
        Ok(Some(bytes))
    }

    /// Replaces a file atomically, so a crash leaves the old or the new one.
    fn write(&self, name: &str, bytes: &[u8]) -> io::Result<()> {
        let temporary = self.0.join(format!("{name}.tmp"));
        let mut file = OpenOptions::new()
            .write(true)
            .create(true)
            .truncate(true)
            .mode(0o600)
            .open(&temporary)?;
        file.write_all(bytes)?;
        file.sync_all()?;
        fs::rename(&temporary, self.0.join(name))?;
        File::open(&self.0)?.sync_all()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn ip(addr: &str) -> TransportAddr {
        TransportAddr::Ip(addr.parse().unwrap())
    }

    #[test]
    fn remembers_peers_within_bounds() {
        let mut state = State::default();
        let id = SecretKey::from_bytes(&[1; 32]).public();
        let relay = TransportAddr::Relay("https://relay.example".parse().unwrap());
        state.remember(id, [relay.clone(), ip("10.0.0.1:1")]);
        state.remember(id, [ip("10.0.0.2:2")]);
        assert_eq!(
            state.peers,
            [EndpointAddr::from_parts(id, [relay, ip("10.0.0.2:2")])]
        );
        state.remember(id, []);
        assert_eq!(state.peers[0].addrs.len(), 2);
        for seed in 2..=(MAX_PEERS as u8 + 5) {
            state.remember(SecretKey::from_bytes(&[seed; 32]).public(), []);
        }
        assert_eq!(state.peers.len(), MAX_PEERS);
    }

    #[test]
    fn a_new_relay_replaces_the_old_one() {
        let id = SecretKey::from_bytes(&[1; 32]).public();
        let relay =
            |name: &str| TransportAddr::Relay(format!("https://{name}.example").parse().unwrap());
        let mut state = State::default();
        state.remember(id, [relay("use1"), ip("10.0.0.1:1")]);
        state.remember(id, [relay("euc1")]);
        let expected = [EndpointAddr::from_parts(
            id,
            [relay("euc1"), ip("10.0.0.1:1")],
        )];
        assert_eq!(state.peers, expected);
        // Of several, the first counts.
        state.remember(id, [ip("10.0.0.1:1"), relay("use1"), relay("euc1")]);
        assert_eq!(state.peers[0].relay_urls().count(), 1);
        assert!(state.peers[0].addrs.contains(&relay("use1")));

        // A file from before may hold both.
        state.peers[0].addrs.insert(relay("euc1"));
        state.remember(id, []);
        assert_eq!(state.peers[0].relay_urls().count(), 1);
        assert_eq!(state.peers[0].ip_addrs().count(), 1);
    }

    #[test]
    fn the_relay_in_use_is_saved() {
        let [old, new]: [RelayUrl; 2] =
            ["https://use1.example", "https://euc1.example"].map(|url| url.parse().unwrap());
        let pick = |saved: Option<&RelayUrl>, old_used, new_used| {
            let seen = [(old.clone(), old_used), (new.clone(), new_used)];
            let reversed = seen.clone().into_iter().rev();
            let picked = current_relay(saved, seen.clone());
            if saved.is_some() || old_used != new_used {
                assert_eq!(picked, current_relay(saved, reversed));
            }
            picked
        };
        assert_eq!(pick(Some(&old), false, true).as_ref(), Some(&new));
        assert_eq!(pick(Some(&old), true, true).as_ref(), Some(&old));
        assert_eq!(pick(Some(&old), false, false).as_ref(), Some(&old));
        assert_eq!(pick(None, true, false).as_ref(), Some(&old));
        assert!(pick(None, false, false).is_some());
        assert_eq!(current_relay(Some(&old), []), None);
    }

    #[test]
    fn a_state_without_a_main_device_still_loads() {
        let old = r#"{"namespace":null,"peers":[],"port_v4":7,"last_sync_ms":9}"#;
        let mut state: State = serde_json::from_str(old).unwrap();
        assert_eq!((state.main_device_id, state.main_epoch), (None, 0));
        state.main_device_id = Some(SecretKey::from_bytes(&[1; 32]).public());
        let saved = serde_json::to_vec(&state).unwrap();
        assert_eq!(serde_json::from_slice::<State>(&saved).unwrap(), state);
    }

    #[test]
    fn switching_forgets_the_old_document() {
        let mut state = State {
            port_v4: 7,
            last_sync_ms: 9,
            main_device_id: Some(SecretKey::from_bytes(&[1; 32]).public()),
            main_epoch: 9,
            delivered: BTreeMap::from([(
                "global/settings".into(),
                Delivered {
                    timestamp_us: 9,
                    author: "a".into(),
                },
            )]),
            ..State::default()
        };
        state.remember(SecretKey::from_bytes(&[1; 32]).public(), []);
        state.switch(None);
        assert_eq!(
            state,
            State {
                port_v4: 7,
                ..State::default()
            }
        );
    }
}
