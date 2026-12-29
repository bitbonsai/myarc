//! The iroh endpoint and the document, blob and gossip protocols on top of it.

use std::collections::{BTreeMap, BTreeSet};
use std::net::{Ipv4Addr, Ipv6Addr, SocketAddr};
use std::sync::{Arc, Mutex, MutexGuard, PoisonError};
use std::time::Duration;

use anyhow::{Context, Result, anyhow, bail, ensure};
use iroh::endpoint::{BindOpts, Builder, presets};
use iroh::protocol::Router;
use iroh::{Endpoint, EndpointId, RelayMode, RelayUrl};
use iroh_blobs::api::Store as Blobs;
use iroh_blobs::api::blobs::BlobStatus;
use iroh_blobs::protocol::{ChunkRanges, ChunkRangesExt, GetRequest};
use iroh_blobs::store::GcConfig;
use iroh_blobs::store::fs::{FsStore, options::Options};
use iroh_blobs::{BlobsProtocol, Hash};
use iroh_docs::actor::SyncHandle;
use iroh_docs::api::Doc;
use iroh_docs::engine::{DefaultAuthorStorage, Engine, LiveEvent, ProtectCallbackHandler};
use iroh_docs::protocol::Docs;
use iroh_docs::store::DownloadPolicy;
use iroh_docs::{AuthorId, NamespaceId};
use iroh_gossip::net::Gossip;
use n0_future::StreamExt;
use n0_future::task::AbortOnDropHandle;
use tokio::sync::Notify;
use tokio::time::{Instant, timeout};

use crate::now_ms;
use crate::pair::PairHandler;
use crate::state::{DataDir, State};

/// How often replaced payload versions are deleted from disk.
const GC_INTERVAL: Duration = Duration::from_secs(10 * 60);
const CONNECT_TIMEOUT: Duration = Duration::from_secs(15);
const FETCH_TIMEOUT: Duration = Duration::from_secs(120);
const BLAKE3_CHUNK: u64 = 1024;
/// A sync that takes longer to fail was cut off by a dead connection, which iroh
/// notices after 15 s at the earliest.
const CLOSE_LIMIT: Duration = Duration::from_secs(10);
/// Devices remembered as possible sources of content.
const MAX_PROVIDERS: usize = 64;

pub struct Node {
    pub endpoint: Endpoint,
    pub docs: Docs,
    pub blobs: Blobs,
    pub author: AuthorId,
    sync: SyncHandle,
    router: Router,
}

/// Prepares an endpoint. A custom relay replaces number 0's relays and address
/// lookup, so such a device talks to no third-party service.
pub fn builder(relay: Option<&RelayUrl>) -> Builder {
    match relay {
        Some(url) => {
            Endpoint::builder(presets::Minimal).relay_mode(RelayMode::custom([url.clone()]))
        }
        None => Endpoint::builder(presets::N0),
    }
}

impl Node {
    /// Starts the node. `pairing` makes the handler for devices that want to
    /// pair, given this device's id.
    pub async fn start(
        dir: &DataDir,
        state: &State,
        relay: Option<&RelayUrl>,
        relay_only: bool,
        pairing: impl FnOnce(EndpointId) -> PairHandler,
    ) -> Result<Self> {
        let key = dir.secret_key()?;
        let bind = |ports: (u16, u16)| {
            let builder = builder(relay);
            let key = key.clone();
            async move {
                let builder = builder.secret_key(key);
                if relay_only {
                    return Ok(builder.clear_ip_transports().bind().await?);
                }
                builder
                    .bind_addr((Ipv4Addr::UNSPECIFIED, ports.0))?
                    .bind_addr_with_opts(
                        (Ipv6Addr::UNSPECIFIED, ports.1),
                        BindOpts::default().set_is_required(false),
                    )?
                    .bind()
                    .await
                    .map_err(|err| anyhow!("cannot open a network socket: {err}"))
            }
        };
        let saved = (state.port_v4, state.port_v6);
        let endpoint = match bind(saved).await {
            Ok(endpoint) => endpoint,
            // Another program took the saved port. Paired devices then find the
            // new one through the relay, or when this device dials them.
            Err(_) if saved != (0, 0) => bind((0, 0)).await?,
            Err(err) => return Err(err),
        };
        let pairing = pairing(endpoint.id());
        match Self::spawn(dir, endpoint.clone(), pairing).await {
            Ok(node) => Ok(node),
            Err(err) => {
                endpoint.close().await;
                Err(err)
            }
        }
    }

    async fn spawn(dir: &DataDir, endpoint: Endpoint, pairing: PairHandler) -> Result<Self> {
        // The document store holds an exclusive file lock, so a second process
        // on the same directory stops here.
        let replicas = iroh_docs::store::Store::persistent(dir.path().join("docs.redb"))
            .context("cannot open the sync store; is another myarc-sync using it?")?;
        let (protect, protect_cb) = ProtectCallbackHandler::new();
        let blob_dir = dir.path().join("blobs");
        let mut options = Options::new(&blob_dir);
        options.gc = Some(GcConfig {
            interval: GC_INTERVAL,
            add_protected: Some(protect_cb),
        });
        let store = FsStore::load_with_opts(blob_dir.join("blobs.db"), options)
            .await
            .map_err(|err| anyhow!("cannot open the content store: {err}"))?;
        let blobs: Blobs = store.into();
        let gossip = Gossip::builder().spawn(endpoint.clone());
        let engine = Engine::spawn(
            endpoint.clone(),
            gossip.clone(),
            replicas,
            blobs.clone(),
            blobs.downloader(&endpoint),
            DefaultAuthorStorage::Persistent(dir.path().join("default-author")),
            Some(protect),
        )
        .await
        .context("cannot start document sync")?;
        let author = engine.default_author.get();
        let sync = engine.sync.clone();
        let docs = Docs::new(engine);
        let router = Router::builder(endpoint.clone())
            .accept(iroh_blobs::ALPN, BlobsProtocol::new(&blobs, None))
            .accept(iroh_gossip::ALPN, gossip)
            .accept(iroh_docs::ALPN, docs.clone())
            .accept(crate::wire::ALPN, pairing)
            .spawn();
        Ok(Self {
            endpoint,
            docs,
            blobs,
            author,
            sync,
            router,
        })
    }

    /// The bound UDP ports, IPv4 then IPv6.
    pub fn ports(&self) -> (u16, u16) {
        let sockets = self.endpoint.bound_sockets();
        let port = |v4: bool| {
            sockets
                .iter()
                .find(|addr| addr.is_ipv4() == v4)
                .map_or(0, SocketAddr::port)
        };
        (port(true), port(false))
    }

    /// Stores content under `key` and returns once both stores are on disk.
    pub async fn write(&self, doc: &Doc, key: String, value: Vec<u8>) -> Result<()> {
        doc.set_bytes(self.author, key, value).await?;
        self.flush().await
    }

    pub async fn flush(&self) -> Result<()> {
        self.blobs
            .sync_db()
            .await
            .map_err(|err| anyhow!("cannot flush the content store: {err}"))?;
        self.sync.flush_store().await
    }

    pub async fn has(&self, hash: Hash) -> bool {
        matches!(
            self.blobs.blobs().status(hash).await,
            Ok(BlobStatus::Complete { .. })
        )
    }

    /// Reads local content, refusing anything longer than `max` bytes. The entry
    /// that named the hash states a length too, but that is only a claim.
    pub async fn read(&self, hash: Hash, max: u64) -> Result<Vec<u8>> {
        match self.blobs.blobs().status(hash).await {
            Ok(BlobStatus::Complete { size }) if size <= max => {}
            Ok(BlobStatus::Complete { .. }) => bail!("content exceeds the size limit"),
            _ => bail!("content is not available"),
        }
        let bytes = self
            .blobs
            .blobs()
            .get_bytes(hash)
            .await
            .map_err(|err| anyhow!("cannot read content: {err}"))?;
        Ok(bytes.into())
    }

    /// Closes every protocol and the endpoint, flushing the stores.
    pub async fn shutdown(self) {
        // Flush first: closing connections can outlast the exit deadline.
        self.flush().await.ok();
        self.router.shutdown().await.ok();
    }
}

/// Downloads content from the first provider that has all of it.
///
/// The request asks for the first `max` bytes only, so a device that lies about
/// the length can't fill the disk. That is why the engine's own downloads,
/// which have no size limit, are switched off in [`ActiveDoc::open`].
pub async fn fetch(
    endpoint: Endpoint,
    blobs: Blobs,
    hash: Hash,
    max: u64,
    providers: Vec<EndpointId>,
) -> Result<()> {
    for provider in providers {
        let attempt = async {
            let connection = timeout(
                CONNECT_TIMEOUT,
                endpoint.connect(provider, iroh_blobs::ALPN),
            )
            .await??;
            let chunks = ChunkRanges::chunks(..max.div_ceil(BLAKE3_CHUNK));
            blobs
                .remote()
                .execute_get(connection, GetRequest::blob_ranges(hash, chunks))
                .complete()
                .await?;
            anyhow::Ok(())
        };
        // A provider may not have the content yet, so a failure means "next".
        if let Ok(Ok(())) = timeout(FETCH_TIMEOUT, attempt).await
            && let Ok(BlobStatus::Complete { .. }) = blobs.blobs().status(hash).await
        {
            return Ok(());
        }
    }
    bail!("no device could provide the content")
}

/// What the live events of a document add up to.
#[derive(Debug, Default)]
pub struct Live {
    pub neighbors: BTreeSet<EndpointId>,
    /// Devices that sent an entry, and so probably have its content.
    pub providers: BTreeSet<EndpointId>,
    /// Whether a sync succeeded since the document was opened.
    pub synced: bool,
    pub last_sync_ms: u64,
    pub sync_error: Option<String>,
    /// How the latest sync with each device went.
    syncs: BTreeMap<EndpointId, Synced>,
    /// The event stream ended while the document was still active.
    pub closed: bool,
}

#[derive(Debug)]
struct Synced {
    /// When the engine last reported the end of a sync, good or bad.
    ended: Instant,
    /// Whether that sync was good.
    working: bool,
    /// When the last good one started. It carried every write from before.
    good: Option<Instant>,
}

/// The open document and its event subscription.
///
/// Events are folded into [`Live`] and wake the main loop, which then reads the
/// document itself. Nothing queues up, so a flood of remote entries can neither
/// grow memory nor block the engine while the main loop waits on it.
pub struct ActiveDoc {
    pub doc: Doc,
    live: Arc<Mutex<Live>>,
    _events: AbortOnDropHandle<()>,
}

impl ActiveDoc {
    pub async fn open(doc: Doc, wake: Arc<Notify>) -> Result<Self> {
        doc.set_download_policy(DownloadPolicy::NothingExcept(Vec::new()))
            .await?;
        let mut events = doc.subscribe().await?;
        let live = Arc::new(Mutex::new(Live::default()));
        let shared = live.clone();
        let task = tokio::spawn(async move {
            while let Some(event) = events.next().await {
                if let Ok(event) = event {
                    lock(&shared).apply(event);
                    wake.notify_one();
                }
            }
            lock(&shared).closed = true;
            wake.notify_one();
        });
        Ok(Self {
            doc,
            live,
            _events: AbortOnDropHandle::new(task),
        })
    }

    pub fn id(&self) -> NamespaceId {
        self.doc.id()
    }

    pub fn live(&self) -> MutexGuard<'_, Live> {
        lock(&self.live)
    }

    /// Makes the engine forget which syncs are running.
    ///
    /// iroh-docs 0.101 runs one sync per device at a time, and skips further ones
    /// without a word. When the other device answers that it is already syncing,
    /// the engine leaves its own sync marked as running until that device dials.
    /// If it never does, nothing syncs anymore. Leaving clears the mark, and the
    /// next `start_sync` joins again.
    pub async fn reset(&self) -> Result<()> {
        self.doc.leave().await?;
        // The engine reports no lost neighbors for a document it left.
        self.live().neighbors.clear();
        Ok(())
    }
}

fn lock(live: &Mutex<Live>) -> MutexGuard<'_, Live> {
    live.lock().unwrap_or_else(PoisonError::into_inner)
}

impl Live {
    fn apply(&mut self, event: LiveEvent) {
        match event {
            LiveEvent::InsertRemote { from, .. } => {
                if self.providers.len() < MAX_PROVIDERS {
                    self.providers.insert(from);
                }
            }
            LiveEvent::NeighborUp(peer) => {
                self.neighbors.insert(peer);
            }
            LiveEvent::NeighborDown(peer) => {
                self.neighbors.remove(&peer);
            }
            LiveEvent::SyncFinished(sync) => {
                let took = sync.finished.duration_since(sync.started);
                self.finished(sync.peer, took.unwrap_or_default(), sync.result.err());
            }
            // The wake-up alone makes the main loop look at the content again.
            LiveEvent::ContentReady { .. }
            | LiveEvent::PendingContentReady
            | LiveEvent::InsertLocal { .. } => {}
        }
    }

    fn finished(&mut self, peer: EndpointId, took: Duration, error: Option<String>) {
        let now = Instant::now();
        let error = error.filter(|error| !self.only_close_failed(peer, took, error));
        if self.syncs.len() < MAX_PROVIDERS || self.syncs.contains_key(&peer) {
            let sync = self.syncs.entry(peer).or_insert(Synced {
                ended: now,
                working: false,
                good: None,
            });
            sync.ended = now;
            sync.working = error.is_none();
            if error.is_none() {
                sync.good = now.checked_sub(took);
            }
        }
        if error.is_none() {
            if self.providers.len() < MAX_PROVIDERS {
                self.providers.insert(peer);
            }
            self.synced = true;
            self.last_sync_ms = now_ms();
        }
        self.sync_error = error;
    }

    /// Devices to expect an answer from: those connected, and those whose latest
    /// sync worked. One that crashed and came back can sync without counting as
    /// connected.
    pub fn reachable(&self) -> BTreeSet<EndpointId> {
        let working = self.syncs.iter().filter(|(_, sync)| sync.working);
        let working = working.map(|(id, _)| id);
        self.neighbors.iter().chain(working).copied().collect()
    }

    /// Whether a good sync with a device started at `time` or later.
    pub fn synced_since(&self, peer: &EndpointId, time: Instant) -> bool {
        let good = self.syncs.get(peer).and_then(|sync| sync.good);
        good.is_some_and(|good| good >= time)
    }

    /// Whether any sync with a device ended at `time` or later.
    pub fn ended_since(&self, peer: &EndpointId, time: Instant) -> bool {
        self.syncs.get(peer).is_some_and(|sync| sync.ended >= time)
    }

    /// Whether a sync got through and only its goodbye failed.
    ///
    /// iroh-docs 0.101 has the dialing side read the end of the stream, which
    /// fails if that came along with the last message. The dialer then reports
    /// this error after exchanging every entry. The same text can hide a refusal,
    /// so it only counts from a gossip neighbor, which has this document open. A
    /// neighbor can still refuse because it is syncing with this device already.
    /// The text also hides a connection that died halfway, which takes longer.
    fn only_close_failed(&self, peer: EndpointId, took: Duration, error: &str) -> bool {
        error.starts_with("Failed to close") && took < CLOSE_LIMIT && self.neighbors.contains(&peer)
    }
}

/// Parses `--relay-url`.
pub fn parse_relay(url: &str) -> Result<RelayUrl> {
    let url: RelayUrl = url.parse().map_err(|_| anyhow!("invalid relay URL"))?;
    ensure!(
        matches!(url.scheme(), "http" | "https"),
        "the relay URL must start with https:// or http://"
    );
    Ok(url)
}
