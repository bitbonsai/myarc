//! The main loop: browser commands in, document changes out.

use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};
use std::io::Write;
use std::sync::Arc;
use std::time::Duration;

use anyhow::{Context, Result, anyhow, bail, ensure};
use iroh::endpoint::TransportAddrUsage;
use iroh::{EndpointAddr, EndpointId, RelayUrl, TransportAddr};
use iroh_blobs::Hash;
use iroh_docs::api::protocol::{AddrInfoOptions, ShareMode};
use iroh_docs::store::Query;
use iroh_docs::{Capability, DocTicket, Entry};
use n0_future::StreamExt;
use n0_future::task::AbortOnDropHandle;
use serde::{Deserialize, Serialize};
use tokio::sync::{Notify, mpsc, oneshot};
use tokio::task::JoinSet;
use tokio::time::{Instant, sleep_until, timeout};

use crate::code::{self, Code};
use crate::lan::Lan;
use crate::node::{ActiveDoc, Node, fetch};
use crate::now_ms;
use crate::pair::{self, ANSWER_TIMEOUT, CANCELLED, Desk, PairHandler, Request};
use crate::profile::{GLOBAL_KEY, PROFILE_PREFIX, Push, Slot, decode_envelope};
use crate::protocol::{
    Command, Device, Direction, Event, InitialSync, Line, MAX_BYTES, Nearby, Output, Status,
    SyncState, check_payload, parse_command,
};
use crate::state::{DataDir, Delivered, MAX_PEERS, State, current_relay};
use crate::wire::{Hello, Mode, Paired};

/// How long an exported ticket waits for a relay address.
const ONLINE_TIMEOUT: Duration = Duration::from_secs(3);
/// How long a requested sync shows as "syncing" before it counts as offline.
const SYNC_TIMEOUT: Duration = Duration::from_secs(20);
/// Time for a clean shutdown, inside the protocol's 2 s limit.
const SHUTDOWN_TIMEOUT: Duration = Duration::from_millis(1500);
/// Pause before content that no device could provide is requested again. It
/// doubles up to the maximum.
const FETCH_RETRY_MIN: Duration = Duration::from_secs(2);
const FETCH_RETRY_MAX: Duration = Duration::from_secs(60);
const IDLE_TICK: Duration = Duration::from_secs(30);
/// Gossip announces a write once and can lose it, above all while a connection
/// is still forming. So devices compare documents again soon after a write or a
/// changed connection, and now and then while connected.
const RECHECK_SOON: Duration = Duration::from_secs(2);
const RECHECK_INTERVAL: Duration = Duration::from_secs(300);
/// Pause before the next attempt while a comparison is due or no device is
/// connected. It doubles up to the maximum.
const RETRY_MIN: Duration = Duration::from_secs(4);
const RETRY_MAX: Duration = Duration::from_secs(300);
/// How long the engine may take to report a sync with a connected device before
/// it counts as stuck. It doubles until a sync gets through.
const STUCK_AFTER: Duration = Duration::from_secs(4);
const MAX_TICKET_BYTES: usize = 16 * 1024;
const MAX_DEVICES: usize = 64;
const MAX_DEVICE_BYTES: u64 = 4 * 1024;
/// The document key that names the main device.
const MAIN_KEY: &str = "meta/main";
const MAX_MAIN_BYTES: u64 = 1024;
/// How far another device's clock may be ahead, as in iroh-docs.
const MAX_CLOCK_SKEW_MS: u64 = 10 * 60 * 1000;
const MAX_FETCHES: usize = 8;
/// Document keys followed per document: two for each of 64 Profiles, and the
/// global settings. A paired device could otherwise fill the state file.
const MAX_SLOTS: usize = 2 * 64 + 1;
/// Content hashes remembered as rejected, or as waiting for a retry.
const MAX_REMEMBERED: usize = 256;
pub const MAX_NAME_CHARS: usize = 128;

pub struct Config {
    pub dir: DataDir,
    pub device_name: String,
    pub os: &'static str,
    pub relay: Option<RelayUrl>,
    pub lan_port: Option<u16>,
    pub code_ttl: Duration,
    pub relay_only: bool,
}

/// The value of a `devices/<node_id>` entry.
#[derive(Serialize, Deserialize)]
struct DeviceRecord {
    node_id: String,
    name: String,
    os: String,
    updated_ms: u64,
}

/// The value of [`MAIN_KEY`].
#[derive(Debug, PartialEq, Eq, Serialize, Deserialize)]
struct MainRecord {
    node_id: EndpointId,
    /// The epoch of the pairing that chose this device.
    replace_epoch: u64,
    updated_ms: u64,
}

/// The one device being paired with by comparing codes.
struct Pairing {
    key: u64,
    session_id: String,
    peer: EndpointId,
    direction: Direction,
    /// Takes the user's answer, once the code is on screen.
    answers: Option<mpsc::Sender<bool>>,
    accepted: bool,
    cancelled: bool,
    /// The task of an outgoing pairing. The router runs incoming ones.
    _task: Option<AbortOnDropHandle<()>>,
}

/// A running `start_code_pair` or `join_code`.
struct CodeTask {
    key: u64,
    /// Names the pairing in the result that the offering side gets.
    session_id: String,
    /// The command that still waits for its reply.
    waiting: Option<String>,
    /// The offered code. A joining device has none.
    code: Option<Code>,
    _task: AbortOnDropHandle<()>,
}

pub struct Helper<W> {
    config: Config,
    state: State,
    output: Output<W>,
    wake: Arc<Notify>,
    node: Option<Node>,
    active: Option<ActiveDoc>,
    fetches: JoinSet<(Hash, Result<()>)>,
    fetching: HashSet<Hash>,
    /// When to request failed content again, and the pause that led there.
    retries: HashMap<Hash, (Instant, Duration)>,
    /// Unusable content, by document key.
    rejected: HashSet<(String, Hash)>,
    /// Whether the browser knows that the document has too many Profiles.
    overflowed: bool,
    /// The pairing task that shared or joined the document but hasn't reported
    /// back. The browser has to know what was agreed before it sees content.
    settling: Option<u64>,
    syncing_until: Option<Instant>,
    /// When to compare documents with, or dial, the known devices again.
    dial_at: Instant,
    retry_delay: Duration,
    /// Devices to compare documents with, by a sync that starts at `due_since`
    /// or later.
    due: BTreeSet<EndpointId>,
    due_since: Instant,
    /// When the engine was first asked for a sync it hasn't reported on.
    asked_at: Option<Instant>,
    stuck_after: Duration,
    neighbors: BTreeSet<EndpointId>,
    updated_ms: u64,
    /// Whether the newest workspace or settings are still downloading.
    waiting: bool,
    last_status: Option<Status>,
    lan: Option<Lan>,
    desk: Desk,
    requests: mpsc::Receiver<Request>,
    last_key: u64,
    pairing: Option<Pairing>,
    offer: Option<CodeTask>,
    joining: Option<CodeTask>,
}

/// What a successful command adds to its reply.
#[derive(Default)]
struct Reply {
    node_id: Option<String>,
    has_doc: Option<bool>,
    ticket: Option<String>,
    session_id: Option<String>,
    code: Option<String>,
    expires_in_secs: Option<u64>,
    peer_name: Option<String>,
    initial_sync: Option<InitialSync>,
    replace_epoch: Option<u64>,
}

impl<W: Write> Helper<W> {
    pub fn new(config: Config, state: State, output: W) -> Self {
        let (desk, requests) = mpsc::channel(16);
        Self {
            config,
            state,
            output: Output(output),
            wake: Arc::new(Notify::new()),
            node: None,
            active: None,
            fetches: JoinSet::new(),
            fetching: HashSet::new(),
            retries: HashMap::new(),
            rejected: HashSet::new(),
            overflowed: false,
            settling: None,
            syncing_until: None,
            dial_at: Instant::now(),
            retry_delay: RETRY_MIN,
            due: BTreeSet::new(),
            due_since: Instant::now(),
            asked_at: None,
            stuck_after: STUCK_AFTER,
            neighbors: BTreeSet::new(),
            updated_ms: 0,
            waiting: false,
            last_status: None,
            lan: None,
            desk: Desk(desk),
            requests,
            last_key: 0,
            pairing: None,
            offer: None,
            joining: None,
        }
    }

    /// Runs until `shutdown`, end of input, or the browser stops reading.
    pub async fn run(mut self, mut input: mpsc::Receiver<Line>) -> Result<()> {
        let result = self.serve(&mut input).await;
        self.fetches.abort_all();
        self.active = None;
        self.lan = None;
        self.pairing = None;
        self.offer = None;
        self.joining = None;
        if let Some(node) = self.node.take() {
            timeout(SHUTDOWN_TIMEOUT, node.shutdown()).await.ok();
        }
        result
    }

    async fn serve(&mut self, input: &mut mpsc::Receiver<Line>) -> Result<()> {
        let wake = self.wake.clone();
        loop {
            let deadline = self.deadline();
            tokio::select! {
                line = input.recv() => match line {
                    None | Some(Line::Eof) => return Ok(()),
                    Some(Line::TooLong) => {
                        self.error("line exceeds the 8 MiB limit")?;
                        continue;
                    }
                    Some(Line::Text(line)) => {
                        if line.iter().all(u8::is_ascii_whitespace) {
                            continue;
                        }
                        if !self.command(&line).await? {
                            return Ok(());
                        }
                    }
                },
                () = wake.notified() => {}
                Some(request) = self.requests.recv() => self.serve_request(request).await?,
                Some(done) = self.fetches.join_next() => {
                    if let Ok((hash, result)) = done {
                        self.fetching.remove(&hash);
                        self.schedule_retry(hash, result.is_err());
                    }
                }
                () = sleep_until(deadline) => {}
            }
            self.dial().await;
            self.refresh().await?;
        }
    }

    fn deadline(&self) -> Instant {
        let now = Instant::now();
        let retries = self.retries.values().map(|(at, _)| *at);
        retries
            .filter(|at| *at > now)
            .chain(self.syncing_until)
            .chain(self.active.as_ref().map(|_| self.dial_at))
            .fold(now + IDLE_TICK, Instant::min)
    }

    fn schedule_retry(&mut self, hash: Hash, failed: bool) {
        let previous = self.retries.remove(&hash);
        if failed {
            if self.retries.len() >= MAX_REMEMBERED {
                self.retries.clear();
            }
            let delay = previous.map_or(FETCH_RETRY_MIN, |(_, delay)| {
                (delay * 2).min(FETCH_RETRY_MAX)
            });
            self.retries.insert(hash, (Instant::now() + delay, delay));
        }
    }

    fn error(&mut self, message: &str) -> Result<()> {
        Ok(self.output.emit(&Event::Error { message })?)
    }

    /// Handles one command. Returns false after `shutdown`.
    async fn command(&mut self, line: &[u8]) -> Result<bool> {
        let (id, command) = match parse_command(line) {
            Ok(parsed) => parsed,
            Err(rejected) => {
                match rejected.id {
                    Some(id) => self.reply(&id, Err(anyhow!(rejected.message)))?,
                    None => self.error(rejected.message)?,
                }
                return Ok(true);
            }
        };
        let shutdown = matches!(command, Command::Shutdown);
        let force_status = matches!(
            command,
            Command::Start
                | Command::JoinTicket(_)
                | Command::JoinCode { .. }
                | Command::SyncNow
                | Command::Leave
        );
        let result = match command {
            // These two reply once their background task knows the outcome.
            Command::StartCodePair => match self.start_code_pair(&id) {
                Ok(()) => return Ok(true),
                Err(err) => Err(err),
            },
            Command::JoinCode { code, mode } if !code.trim_start().starts_with("doc") => {
                match self.join_code(&id, &code, mode) {
                    Ok(()) => return Ok(true),
                    Err(err) => Err(err),
                }
            }
            // The other device doesn't hear about a ticket being used.
            Command::JoinCode { mode, .. } if mode != Mode::Merge => {
                Err(anyhow!("a ticket can only merge; use a pairing code"))
            }
            Command::JoinCode { code: ticket, .. } => self.join_ticket(&ticket).await,
            Command::CancelCodePair => self.cancel_code_pair(),
            Command::PairPeer { node_id, mode } => self.pair_peer(&node_id, mode),
            Command::PairRespond { session_id, accept } => self.pair_respond(&session_id, accept),
            Command::Start => self.start().await,
            Command::ExportTicket => self.export_ticket().await,
            Command::JoinTicket(ticket) => self.join_ticket(&ticket).await,
            Command::Push(push) => self.push(push).await,
            Command::SyncNow => self.sync_now().await,
            Command::Leave => self.leave().await,
            Command::Shutdown => Ok(Reply::default()),
        };
        if force_status && result.is_ok() {
            self.last_status = None;
        }
        self.reply(&id, result)?;
        Ok(!shutdown)
    }

    fn reply(&mut self, id: &str, result: Result<Reply>) -> Result<()> {
        let ok = result.is_ok();
        let (reply, error) = match result {
            Ok(reply) => (reply, None),
            Err(err) => (Reply::default(), Some(format!("{err:#}"))),
        };
        Ok(self.output.emit(&Event::Reply {
            id,
            ok,
            node_id: reply.node_id,
            has_doc: reply.has_doc,
            ticket: reply.ticket,
            session_id: reply.session_id,
            code: reply.code,
            expires_in_secs: reply.expires_in_secs,
            peer_name: reply.peer_name,
            initial_sync: reply.initial_sync,
            replace_epoch: reply.replace_epoch,
            error,
        })?)
    }

    fn node(&self) -> Result<&Node> {
        self.node.as_ref().context("sync is not started")
    }

    fn active(&self) -> Result<(&Node, &ActiveDoc)> {
        let node = self.node()?;
        let active = self.active.as_ref().context("no active document")?;
        Ok((node, active))
    }

    async fn start(&mut self) -> Result<Reply> {
        if self.node.is_none() {
            let relay = self.config.relay.as_ref();
            let (name, desk) = (self.config.device_name.clone(), self.desk.clone());
            let os = self.config.os;
            let pairing = |me| PairHandler::new(me, name, os, desk);
            let relay_only = self.config.relay_only;
            let node =
                Node::start(&self.config.dir, &self.state, relay, relay_only, pairing).await?;
            (self.state.port_v4, self.state.port_v6) = node.ports();
            if let Some(port) = self.config.lan_port {
                let (endpoint, wake) = (node.endpoint.clone(), self.wake.clone());
                self.lan = Some(Lan::start(endpoint, self.hello(), port, wake));
            }
            self.node = Some(node);
        }
        let node = self.node()?;
        let node_id = node.endpoint.id().to_string();
        if self.active.is_none() {
            let mut state = self.state.clone();
            let doc = match state.namespace {
                Some(id) => node
                    .docs
                    .open(id)
                    .await?
                    .context("the saved document is missing")?,
                None => {
                    let doc = node.docs.create().await?;
                    node.flush().await?;
                    state.switch(Some(doc.id()));
                    doc
                }
            };
            let active = ActiveDoc::open(doc, self.wake.clone()).await?;
            self.config.dir.save_state(&state)?;
            self.state = state;
            self.active = Some(active);
            self.begin_sync().await?;
        }
        Ok(Reply {
            node_id: Some(node_id),
            has_doc: Some(true),
            ..Reply::default()
        })
    }

    async fn export_ticket(&mut self) -> Result<Reply> {
        let (node, _) = self.active()?;
        // Without a relay the ticket still works on the same network.
        timeout(ONLINE_TIMEOUT, node.endpoint.online()).await.ok();
        Ok(Reply {
            ticket: Some(self.share().await?),
            ..Reply::default()
        })
    }

    /// A ticket that lets its holder read and write the active document.
    async fn share(&self) -> Result<String> {
        let (node, active) = self.active()?;
        ensure!(
            !node.endpoint.addr().is_empty(),
            "this device has no network address yet"
        );
        let ticket = active
            .doc
            .share(ShareMode::Write, AddrInfoOptions::RelayAndAddresses)
            .await?;
        Ok(ticket.to_string())
    }

    async fn join_ticket(&mut self, ticket: &str) -> Result<Reply> {
        let me = self.node()?.endpoint.id();
        let ticket = parse_ticket(ticket, me)?;
        // Whoever is pairing agreed to the document that is open now.
        self.cancel_pairing()?;
        self.stop_joining()?;
        self.join(ticket).await?;
        Ok(Reply {
            node_id: Some(me.to_string()),
            initial_sync: Some(InitialSync::Merge),
            replace_epoch: Some(0),
            ..Reply::default()
        })
    }

    /// Opens the document of a ticket in place of the active one.
    async fn join(&mut self, ticket: DocTicket) -> Result<()> {
        let node = self.node()?;
        let DocTicket { capability, nodes } = ticket;
        let id = capability.id();
        let switching = self.active.as_ref().is_none_or(|active| active.id() != id);
        let mut state = self.state.clone();
        let mut opened = None;
        if switching {
            let doc = node.docs.import_namespace(capability).await?;
            node.flush().await?;
            opened = Some(ActiveDoc::open(doc, self.wake.clone()).await?);
            state.switch(Some(id));
        }
        for peer in nodes {
            state.remember(peer.id, peer.addrs);
        }
        // From here on a restart resumes the joined document.
        self.config.dir.save_state(&state)?;
        self.state = state;
        if let Some(opened) = opened {
            self.stop_offer()?;
            let previous = self.active.replace(opened);
            self.forget_progress();
            if let Some(previous) = previous {
                self.drop_doc(previous).await?;
            }
        }
        self.begin_sync().await
    }

    fn hello(&self) -> Hello {
        Hello {
            name: self.config.device_name.clone(),
            os: self.config.os.to_owned(),
        }
    }

    fn next_key(&mut self) -> u64 {
        self.last_key += 1;
        self.last_key
    }

    fn pair_peer(&mut self, node_id: &str, mode: Mode) -> Result<Reply> {
        let (node, _) = self.active()?;
        ensure!(self.pairing.is_none(), "another pairing is in progress");
        let known = node_id.parse::<EndpointId>().ok().and_then(|id| {
            let peers = self.lan.as_ref()?.peers();
            Some(EndpointAddr::from_parts(id, peers.0.get(&id)?.transports()))
        });
        let peer = known.context("that device is not nearby")?;
        let endpoint = node.endpoint.clone();
        let session_id = session_id()?;
        let key = self.next_key();
        let id = peer.id;
        let (hello, desk) = (self.hello(), self.desk.clone());
        let task = pair::outgoing(endpoint, peer, hello, mode, desk, key, ANSWER_TIMEOUT);
        self.pairing = Some(Pairing {
            key,
            session_id: session_id.clone(),
            peer: id,
            direction: Direction::Outgoing,
            answers: None,
            accepted: false,
            cancelled: false,
            _task: Some(AbortOnDropHandle::new(tokio::spawn(task))),
        });
        Ok(Reply {
            session_id: Some(session_id),
            ..Reply::default()
        })
    }

    fn pair_respond(&mut self, session_id: &str, accept: bool) -> Result<Reply> {
        let pairing = self
            .pairing
            .as_mut()
            .filter(|pairing| pairing.session_id == session_id && !pairing.cancelled)
            .context("this pairing has ended")?;
        if !accept {
            self.cancel_pairing()?;
            return Ok(Reply::default());
        }
        let answers = pairing.answers.as_ref().context("no code to confirm yet")?;
        ensure!(!pairing.accepted, "this pairing was already confirmed");
        answers
            .try_send(true)
            .map_err(|_| anyhow!("this pairing has ended"))?;
        pairing.accepted = true;
        Ok(Reply::default())
    }

    /// Declines the current pairing. From here on it can't get a ticket.
    fn cancel_pairing(&mut self) -> Result<()> {
        let Some(pairing) = &mut self.pairing else {
            return Ok(());
        };
        pairing.cancelled = true;
        if let Some(answers) = &pairing.answers {
            // The task tells the other device, then reports back.
            answers.try_send(false).ok();
        } else if pairing.direction == Direction::Outgoing {
            let key = pairing.key;
            self.finish_pairing(key, Err(CANCELLED.to_owned()))?;
        }
        Ok(())
    }

    fn finish_pairing(&mut self, key: u64, result: Result<Paired, String>) -> Result<()> {
        let Some(pairing) = self.pairing.take_if(|pairing| pairing.key == key) else {
            return Ok(());
        };
        // The browser never heard of a request that failed before its code.
        if pairing.answers.is_none() && pairing.direction == Direction::Incoming {
            return Ok(());
        }
        self.pair_result(&pairing.session_id, &result)
    }

    fn pair_result(&mut self, session_id: &str, result: &Result<Paired, String>) -> Result<()> {
        let paired = result.as_ref().ok();
        self.output.emit(&Event::PairResult {
            session_id,
            ok: paired.is_some(),
            peer_name: paired.map(|paired| paired.name.as_str()),
            initial_sync: paired.map(|paired| paired.mode.into()),
            replace_epoch: paired.map(|paired| paired.replace_epoch),
            error: result.as_ref().err().map(String::as_str),
        })?;
        if paired.is_some() {
            self.last_status = None;
        }
        Ok(())
    }

    fn start_code_pair(&mut self, id: &str) -> Result<()> {
        self.active()?;
        self.stop_offer()?;
        let code = Code::generate()?;
        let session_id = format!("code-{}", session_id()?);
        let key = self.next_key();
        let (relay, ttl) = (self.config.relay.clone(), self.config.code_ttl);
        let (hello, desk) = (self.hello(), self.desk.clone());
        let task = code::offer(code.clone(), relay, ttl, hello, desk, key);
        self.offer = Some(CodeTask {
            key,
            session_id,
            waiting: Some(id.to_owned()),
            code: Some(code),
            _task: AbortOnDropHandle::new(tokio::spawn(task)),
        });
        Ok(())
    }

    fn cancel_code_pair(&mut self) -> Result<Reply> {
        self.node()?;
        self.stop_offer()?;
        Ok(Reply::default())
    }

    fn join_code(&mut self, id: &str, text: &str, mode: Mode) -> Result<()> {
        let me = self.node()?.endpoint.id();
        let code = Code::parse(text).context("that is not a pairing code")?;
        let own = self.offer.as_ref().and_then(|offer| offer.code.as_ref());
        ensure!(own != Some(&code), "this device is showing that code");
        self.stop_joining()?;
        let session_id = format!("code-{}", session_id()?);
        let key = self.next_key();
        let relay = self.config.relay.clone();
        let (hello, desk) = (self.hello(), self.desk.clone());
        let task = code::join(me, code, relay, hello, mode, desk, key);
        self.joining = Some(CodeTask {
            key,
            session_id,
            waiting: Some(id.to_owned()),
            code: None,
            _task: AbortOnDropHandle::new(tokio::spawn(task)),
        });
        Ok(())
    }

    fn stop_offer(&mut self) -> Result<()> {
        let task = self.offer.take();
        self.stop(task)
    }

    fn stop_joining(&mut self) -> Result<()> {
        let task = self.joining.take();
        self.stop(task)
    }

    /// Ends a code task and answers the command that was waiting for it.
    fn stop(&mut self, task: Option<CodeTask>) -> Result<()> {
        match task.and_then(|task| task.waiting.clone()) {
            Some(id) => self.reply(&id, Err(anyhow!(CANCELLED))),
            None => Ok(()),
        }
    }

    /// Handles what a pairing task asks for.
    async fn serve_request(&mut self, request: Request) -> Result<()> {
        match request {
            Request::Admit { peer, reply } => {
                reply.send(self.admit(peer)?).ok();
            }
            Request::Confirm {
                key,
                peer,
                hello,
                code,
                mode,
                answers,
            } => {
                // Dropping `answers` declines.
                let Some(pairing) = &mut self.pairing else {
                    return Ok(());
                };
                if pairing.key != key || pairing.cancelled {
                    return Ok(());
                }
                pairing.answers = Some(answers);
                self.output.emit(&Event::PairRequest {
                    session_id: &pairing.session_id,
                    peer_node_id: peer.to_string(),
                    peer_name: &hello.name,
                    peer_os: &hello.os,
                    code: &code,
                    direction: pairing.direction,
                    mode,
                    expires_ms: ANSWER_TIMEOUT.as_millis() as u64,
                })?;
            }
            Request::Grant { key, reply } => self.grant(key, reply).await,
            Request::Join { key, ticket, reply } => {
                let result = self.join_paired(key, &ticket).await;
                reply.send(result.map_err(|err| format!("{err:#}"))).ok();
            }
            Request::Offered { key } => {
                if let Some(offer) = self.offer.as_mut().filter(|offer| offer.key == key)
                    && let (Some(id), Some(code)) = (offer.waiting.take(), &offer.code)
                {
                    let reply = Reply {
                        code: Some(code.text()),
                        expires_in_secs: Some(self.config.code_ttl.as_secs()),
                        ..Reply::default()
                    };
                    self.reply(&id, Ok(reply))?;
                }
            }
            Request::Done { key, result } => {
                if let Ok(paired) = &result
                    && self.settling == Some(key)
                    && self.is_settling()
                    && !self.pairing.as_ref().is_some_and(|own| own.cancelled)
                    && let Err(err) = self.choose_main(paired).await
                {
                    self.error(&format!("cannot share the main device: {err:#}"))?;
                }
                self.settling.take_if(|settling| *settling == key);
                self.finish_pairing(key, result.clone())?;
                let done = |task: &mut CodeTask| task.key == key;
                let task = self
                    .offer
                    .take_if(done)
                    .or_else(|| self.joining.take_if(done));
                if let Some(mut task) = task {
                    if let Some(id) = task.waiting.take() {
                        self.last_status = None;
                        let result = result.map(|paired| Reply {
                            peer_name: Some(paired.name),
                            initial_sync: Some(paired.mode.into()),
                            replace_epoch: Some(paired.replace_epoch),
                            ..Reply::default()
                        });
                        self.reply(&id, result.map_err(|error| anyhow!(error)))?;
                    } else if result.is_ok() {
                        // The code was used. One that expires stays quiet.
                        self.pair_result(&task.session_id, &result)?;
                    }
                }
            }
        }
        Ok(())
    }

    /// Lets one device at a time ask to pair.
    fn admit(&mut self, peer: EndpointId) -> Result<Option<u64>> {
        let me = self.node()?.endpoint.id();
        let session_id = match &self.pairing {
            None => session_id()?,
            // Both users clicked Pair at once. The request of the lower id goes
            // ahead, and takes over the session the browser knows.
            Some(own)
                if own.direction == Direction::Outgoing
                    && own.answers.is_none()
                    && own.peer == peer
                    && peer < me =>
            {
                own.session_id.clone()
            }
            Some(_) => return Ok(None),
        };
        let key = self.next_key();
        self.pairing = Some(Pairing {
            key,
            session_id,
            peer,
            direction: Direction::Incoming,
            answers: None,
            accepted: false,
            cancelled: false,
            _task: None,
        });
        Ok(Some(key))
    }

    /// Whether the user agreed to what the pairing task `key` is doing.
    fn agreed(&self, key: u64) -> bool {
        self.pairing
            .as_ref()
            .is_some_and(|pairing| pairing.key == key && pairing.accepted && !pairing.cancelled)
    }

    /// Hands a ticket to an authenticated device. Dropping `reply` refuses.
    async fn grant(&mut self, key: u64, reply: oneshot::Sender<String>) {
        let offered = self.offer.as_ref().is_some_and(|offer| offer.key == key);
        if !offered && !self.agreed(key) {
            return;
        }
        if offered && let Ok(node) = self.node() {
            // A distant device can only reach this one with help from a relay.
            timeout(ONLINE_TIMEOUT, node.endpoint.online()).await.ok();
        }
        if let Ok(ticket) = self.share().await
            && reply.send(ticket).is_ok()
        {
            self.settling = Some(key);
        }
    }

    /// Keeps which device a pairing made the main one. The main device also
    /// tells the document, for devices that join later.
    async fn choose_main(&mut self, paired: &Paired) -> Result<()> {
        let me = self.active()?.0.endpoint.id();
        let main = match paired.mode {
            Mode::Merge => return Ok(()),
            Mode::PreferSelf => Some(me),
            Mode::PreferPeer => paired.peer,
        };
        self.state.main_device_id = main;
        self.state.main_epoch = paired.replace_epoch;
        self.save_state()?;
        if paired.mode == Mode::PreferSelf {
            let record = serde_json::to_vec(&MainRecord {
                node_id: me,
                replace_epoch: paired.replace_epoch,
                updated_ms: now_ms(),
            })?;
            let (node, active) = self.active()?;
            node.write(&active.doc, MAIN_KEY.to_owned(), record).await?;
            self.recheck_write();
        }
        Ok(())
    }

    /// Takes over the main device named in the document, if it was chosen after
    /// the one this device knows.
    async fn read_main(&mut self) -> Result<()> {
        let (node, active) = self.active()?;
        let query = Query::single_latest_per_key().key_exact(MAIN_KEY);
        let Some(entry) = active.doc.get_one(query).await? else {
            return Ok(());
        };
        let hash = entry.content_hash();
        if entry.content_len() > MAX_MAIN_BYTES {
            return Ok(());
        }
        if !node.has(hash).await {
            self.request(hash, MAX_MAIN_BYTES);
            return Ok(());
        }
        let bytes = node.read(hash, MAX_MAIN_BYTES).await?;
        if let Some(main) = parse_main(&bytes, now_ms())
            && main.replace_epoch > self.state.main_epoch
        {
            self.state.main_device_id = Some(main.node_id);
            self.state.main_epoch = main.replace_epoch;
            self.save_state()?;
        }
        Ok(())
    }

    /// Whether a pairing got through but its result isn't out yet.
    fn is_settling(&self) -> bool {
        self.settling.is_some_and(|key| {
            let pairing = self.pairing.as_ref().map(|pairing| pairing.key);
            let codes = [&self.offer, &self.joining];
            let codes = codes.map(|task| task.as_ref().map(|task| task.key));
            pairing == Some(key) || codes.contains(&Some(key))
        })
    }

    /// Joins the document of a device that was just paired with.
    async fn join_paired(&mut self, key: u64, ticket: &str) -> Result<()> {
        let joining = self.joining.as_ref().is_some_and(|task| task.key == key);
        ensure!(joining || self.agreed(key), CANCELLED);
        let mut ticket = parse_ticket(ticket, self.node()?.endpoint.id())?;
        // Add where the device was heard, in case its own list is outdated.
        if let (Some(pairing), Some(lan)) = (&self.pairing, &self.lan)
            && let Some(heard) = lan.peers().0.get(&pairing.peer)
            && let Some(node) = ticket.nodes.iter_mut().find(|node| node.id == pairing.peer)
        {
            node.addrs
                .extend(heard.addrs.iter().copied().map(TransportAddr::Ip));
        }
        self.join(ticket).await?;
        self.settling = Some(key);
        self.last_status = None;
        Ok(())
    }

    async fn push(&mut self, push: Push) -> Result<Reply> {
        let (node, active) = self.active()?;
        let envelope = check_payload(&push).map_err(|message| anyhow!(message))?;
        // Writing what is already current would come back from the other device
        // as a change, and two browsers could bounce it forever. That goes for
        // the same content under another spelling of the Profile's name, too.
        // Replacing with it is news, though.
        let query = Query::single_latest_per_key().key_exact(push.slot.key());
        let current = match active.doc.get_one(query).await? {
            Some(entry) => node.read(entry.content_hash(), MAX_BYTES as u64).await.ok(),
            None => None,
        };
        let current = current.and_then(|bytes| decode_envelope(&push.slot, &bytes).ok());
        let known = current.is_some_and(|current| {
            current.json == push.json && current.replace_epoch >= push.replace_epoch
        });
        if !known {
            node.write(&active.doc, push.slot.key(), envelope).await?;
            self.recheck_write();
        }
        Ok(Reply::default())
    }

    async fn sync_now(&mut self) -> Result<Reply> {
        self.begin_sync().await?;
        Ok(Reply::default())
    }

    async fn leave(&mut self) -> Result<Reply> {
        self.node()?;
        self.cancel_pairing()?;
        self.stop_offer()?;
        self.stop_joining()?;
        let mut state = self.state.clone();
        state.switch(None);
        self.config.dir.save_state(&state)?;
        self.state = state;
        self.forget_progress();
        if let Some(active) = self.active.take() {
            self.drop_doc(active).await?;
        }
        Ok(Reply::default())
    }

    /// Deletes a document, its write key and its entries from this device.
    async fn drop_doc(&self, active: ActiveDoc) -> Result<()> {
        let node = self.node()?;
        let id = active.id();
        let _ = active.doc.leave().await;
        let _ = active.doc.close().await;
        drop(active);
        node.docs.drop_doc(id).await?;
        node.flush().await
    }

    /// Clears what was tracked for the previous document.
    fn forget_progress(&mut self) {
        self.fetches.abort_all();
        self.fetches = JoinSet::new();
        self.fetching.clear();
        self.retries.clear();
        self.rejected.clear();
        self.overflowed = false;
        self.syncing_until = None;
        self.waiting = false;
        self.neighbors.clear();
        self.due.clear();
        self.asked_at = None;
        self.stuck_after = STUCK_AFTER;
    }

    /// Publishes this device and dials the known ones.
    async fn begin_sync(&mut self) -> Result<()> {
        let now = now_ms();
        let (node, active) = self.active()?;
        let node_id = node.endpoint.id().to_string();
        let record = serde_json::to_vec(&DeviceRecord {
            node_id: node_id.clone(),
            name: self.config.device_name.clone(),
            os: self.config.os.to_owned(),
            updated_ms: now,
        })?;
        active.doc.start_sync(self.state.peers.clone()).await?;
        node.write(&active.doc, format!("devices/{node_id}"), record)
            .await?;
        self.updated_ms = now;
        self.retries.clear();
        self.retry_delay = RETRY_MIN;
        self.dial_at = Instant::now() + RETRY_MIN;
        self.syncing_until = (!self.state.peers.is_empty()).then(|| Instant::now() + SYNC_TIMEOUT);
        Ok(())
    }

    /// Has the reachable devices compare documents after a write. One that was
    /// away before gets the write when it connects.
    fn recheck_write(&mut self) {
        self.due = match &self.active {
            Some(active) => active.live().reachable(),
            None => BTreeSet::new(),
        };
        if self.due.is_empty() {
            self.dial_at = self.dial_at.min(Instant::now() + RECHECK_SOON);
        } else {
            self.recheck();
        }
    }

    /// Compares documents soon, and again until every due device took part.
    fn recheck(&mut self) {
        let now = Instant::now();
        self.due_since = now;
        self.retry_delay = RETRY_MIN;
        self.dial_at = self.dial_at.min(now + RECHECK_SOON);
    }

    /// Syncs with the known devices when it is time. The engine tries once and
    /// gives up, so without this a lost write or network would stay lost.
    async fn dial(&mut self) {
        let Some(active) = &self.active else { return };
        let now = Instant::now();
        let (connected, answered) = {
            let live = active.live();
            let was_due = !self.due.is_empty();
            self.due.retain(|id| !live.synced_since(id, self.due_since));
            let connected = !live.neighbors.is_empty();
            if was_due && self.due.is_empty() && connected {
                self.stuck_after = STUCK_AFTER;
                self.dial_at = now + RECHECK_INTERVAL;
            }
            // Only a connected device has to answer fast.
            let mut waiting = self.due.intersection(&live.neighbors);
            let answered = self
                .asked_at
                .is_none_or(|at| waiting.all(|id| live.ended_since(id, at)));
            (connected, answered)
        };
        if answered {
            self.asked_at = None;
        }
        if now < self.dial_at {
            return;
        }
        if self.asked_at.is_some_and(|at| now >= at + self.stuck_after) {
            active.reset().await.ok();
            self.asked_at = None;
            self.stuck_after = (self.stuck_after * 2).min(RETRY_MAX);
        }
        if !self.state.peers.is_empty() {
            active.doc.start_sync(self.state.peers.clone()).await.ok();
            self.asked_at.get_or_insert(now);
        }
        let delay = if connected && self.due.is_empty() {
            RECHECK_INTERVAL
        } else {
            let delay = self.retry_delay;
            self.retry_delay = (delay * 2).min(RETRY_MAX);
            delay
        };
        if delay == RETRY_MAX {
            // Whoever is still due is gone. It syncs when it connects again.
            self.due.clear();
        }
        self.dial_at = now + delay;
    }

    /// Brings the browser up to date with the document: sends new remote
    /// payloads, requests missing content and reports status changes.
    async fn refresh(&mut self) -> Result<()> {
        if self.node.is_none() {
            return Ok(());
        }
        let now = Instant::now();
        if self.syncing_until.is_some_and(|until| until <= now) {
            self.syncing_until = None;
        }
        self.waiting = self.is_settling();
        let mut devices = Vec::new();
        if self.active.is_some() {
            if !self.waiting {
                // A store error must not end the process; the next tick retries.
                let entries = match self.newest_remote().await {
                    Ok(entries) => entries,
                    Err(err) => {
                        self.error(&format!("cannot read the document: {err:#}"))?;
                        BTreeMap::new()
                    }
                };
                for (slot, entry) in entries {
                    self.deliver(&slot, &entry).await?;
                }
                // Like a device record, an unreadable one is left out.
                self.read_main().await.ok();
            }
            devices = self.devices().await.unwrap_or_default();
        }
        self.save_live().await?;
        self.report_status(devices)
    }

    /// The newest acceptable remote entry of each key, unless the browser has
    /// seen it.
    async fn newest_remote(&mut self) -> Result<BTreeMap<Slot, Entry>> {
        let (node, active) = self.active()?;
        let delivered = &self.state.delivered;
        let mut newest: BTreeMap<Slot, Entry> = BTreeMap::new();
        let mut oversized = Vec::new();
        let mut overflow = false;
        for query in [
            Query::key_exact(GLOBAL_KEY),
            Query::key_prefix(PROFILE_PREFIX),
        ] {
            let mut entries = Box::pin(active.doc.get_many(query).await?);
            while let Some(entry) = entries.next().await {
                let entry = entry?;
                let Some(slot) = Slot::parse(entry.key()) else {
                    continue;
                };
                let (key, hash) = (slot.key(), entry.content_hash());
                if entry.author() == node.author
                    || delivered
                        .get(&key)
                        .is_some_and(|seen| written(&entry) <= *seen)
                    || self.rejected.contains(&(key.clone(), hash))
                {
                    continue;
                }
                if entry.content_len() > MAX_BYTES as u64 {
                    if oversized.len() < MAX_DEVICES {
                        oversized.push((slot, hash));
                    }
                    continue;
                }
                if let Some(best) = newest.get_mut(&slot) {
                    if written(&entry) > written(best) {
                        *best = entry;
                    }
                    continue;
                }
                // Keys the browser already follows never lose their place.
                let added = newest
                    .keys()
                    .filter(|slot| !delivered.contains_key(&slot.key()));
                if !delivered.contains_key(&key) && delivered.len() + added.count() >= MAX_SLOTS {
                    overflow = true;
                    continue;
                }
                newest.insert(slot, entry);
            }
        }
        for (slot, hash) in oversized {
            self.reject(hash, &slot, "exceeds the 8 MiB limit")?;
        }
        if overflow && !std::mem::replace(&mut self.overflowed, true) {
            self.error("the document has too many Profiles; some are not synced")?;
        }
        Ok(newest)
    }

    async fn deliver(&mut self, slot: &Slot, entry: &Entry) -> Result<()> {
        let hash = entry.content_hash();
        let node = self.node()?;
        if !node.has(hash).await {
            self.waiting = true;
            self.request(hash, MAX_BYTES as u64);
            return Ok(());
        }
        let bytes = match node.read(hash, MAX_BYTES as u64).await {
            Ok(bytes) => bytes,
            Err(err) => return self.reject(hash, slot, &format!("is unreadable: {err:#}")),
        };
        let push = match decode_envelope(slot, &bytes) {
            Ok(push) => push,
            Err(reason) => return self.reject(hash, slot, reason),
        };
        let event = push.event(entry.author().to_string(), entry.timestamp());
        match self.output.emit(&event) {
            Ok(()) => {}
            Err(err) if err.kind() == std::io::ErrorKind::InvalidData => {
                return self.reject(hash, slot, "exceeds the 8 MiB line limit");
            }
            Err(err) => return Err(err.into()),
        }
        self.state.delivered.insert(slot.key(), written(entry));
        self.save_state()
    }

    /// Reports unusable remote content once and skips it from then on.
    fn reject(&mut self, hash: Hash, slot: &Slot, reason: &str) -> Result<()> {
        if self.rejected.len() >= MAX_REMEMBERED {
            self.rejected.clear();
        }
        if self.rejected.insert((slot.key(), hash)) {
            // An older acceptable entry may be next in line.
            self.wake.notify_one();
            self.error(&format!("remote {} {reason}", slot.key()))?;
        }
        Ok(())
    }

    /// Downloads content in the background, unless it is already on its way.
    fn request(&mut self, hash: Hash, max: u64) {
        if self.fetching.len() >= MAX_FETCHES
            || self.fetching.contains(&hash)
            || self
                .retries
                .get(&hash)
                .is_some_and(|(at, _)| *at > Instant::now())
        {
            return;
        }
        let Ok((node, active)) = self.active() else {
            return;
        };
        let mut providers: Vec<EndpointId> = {
            let live = active.live();
            if live.neighbors.is_empty() {
                // Nobody to ask. A new connection wakes the main loop.
                return;
            }
            let others = live.providers.difference(&live.neighbors);
            live.neighbors.iter().chain(others).copied().collect()
        };
        providers.retain(|id| *id != node.endpoint.id());
        let (endpoint, blobs) = (node.endpoint.clone(), node.blobs.clone());
        self.fetching.insert(hash);
        self.fetches.spawn(async move {
            let result = fetch(endpoint, blobs, hash, max, providers).await;
            (hash, result)
        });
    }

    /// Every device in the document, this one first.
    async fn devices(&mut self) -> Result<Vec<Device>> {
        let (node, active) = self.active()?;
        let me = node.endpoint.id().to_string();
        let mut devices = vec![Device {
            node_id: me.clone(),
            name: self.config.device_name.clone(),
            os: self.config.os.to_owned(),
            updated_ms: self.updated_ms,
            is_self: true,
            is_main: false,
        }];
        let query = Query::single_latest_per_key()
            .key_prefix("devices/")
            .limit(MAX_DEVICES as u64);
        let mut entries = Box::pin(active.doc.get_many(query).await?);
        let mut missing = Vec::new();
        while let Some(entry) = entries.next().await {
            let entry = entry?;
            let Some(id) = entry
                .key()
                .strip_prefix(b"devices/")
                .and_then(|id| std::str::from_utf8(id).ok())
                .filter(|id| *id != me && id.parse::<EndpointId>().is_ok())
            else {
                continue;
            };
            let hash = entry.content_hash();
            if entry.content_len() > MAX_DEVICE_BYTES {
                continue;
            }
            if !node.has(hash).await {
                missing.push(hash);
                continue;
            }
            let Ok(bytes) = node.read(hash, MAX_DEVICE_BYTES).await else {
                continue;
            };
            devices.extend(parse_device(id, &bytes));
        }
        drop(entries);
        for hash in missing {
            self.request(hash, MAX_DEVICE_BYTES);
        }
        let main = self.state.main_device_id.map(|id| id.to_string());
        for device in &mut devices {
            device.is_main = main.as_deref() == Some(device.node_id.as_str());
        }
        Ok(devices)
    }

    /// Saves the addresses of connected devices and the last sync time.
    async fn save_live(&mut self) -> Result<()> {
        let Ok((node, active)) = self.active() else {
            return Ok(());
        };
        let (neighbors, last_sync_ms) = {
            let live = active.live();
            (live.neighbors.clone(), live.last_sync_ms)
        };
        let mut state = self.state.clone();
        state.last_sync_ms = state.last_sync_ms.max(last_sync_ms);
        for &id in neighbors.iter().take(MAX_PEERS) {
            let Some(info) = node.endpoint.remote_info(id).await else {
                continue;
            };
            let (mut addrs, mut relays) = (Vec::new(), Vec::new());
            for addr in info.into_addrs() {
                let in_use = matches!(addr.usage(), TransportAddrUsage::Active);
                match addr.into_addr() {
                    TransportAddr::Relay(relay) => relays.push((relay, in_use)),
                    addr => addrs.push(addr),
                }
            }
            let saved = state.peers.iter().find(|peer| peer.id == id);
            let saved = saved.and_then(|peer| peer.relay_urls().next());
            addrs.extend(current_relay(saved, relays).map(TransportAddr::Relay));
            state.remember(id, addrs);
        }
        if state != self.state {
            self.state = state;
            self.save_state()?;
        }
        let changed: Vec<_> = neighbors
            .symmetric_difference(&self.neighbors)
            .copied()
            .collect();
        self.neighbors = neighbors;
        if !changed.is_empty() {
            self.due.extend(changed);
            self.recheck();
        }
        Ok(())
    }

    /// Saves progress. A full disk is reported, but doesn't stop syncing.
    fn save_state(&mut self) -> Result<()> {
        match self.config.dir.save_state(&self.state) {
            Ok(()) => Ok(()),
            Err(err) => self.error(&format!("{err:#}")),
        }
    }

    /// Devices on the local network that aren't in the document yet.
    fn nearby(&self, devices: &[Device]) -> Vec<Nearby> {
        let Some(lan) = &self.lan else {
            return Vec::new();
        };
        let peers = lan.peers();
        let nearby = peers.0.iter().map(|(id, peer)| Nearby {
            node_id: id.to_string(),
            name: peer.hello.name.clone(),
            os: peer.hello.os.clone(),
        });
        nearby
            .filter(|peer| devices.iter().all(|device| device.node_id != peer.node_id))
            .collect()
    }

    fn report_status(&mut self, devices: Vec<Device>) -> Result<()> {
        let node_id = self.node()?.endpoint.id().to_string();
        let (state, error) = match &self.active {
            None => (SyncState::Idle, String::new()),
            Some(active) => {
                let live = active.live();
                let state = sync_state(&Snapshot {
                    closed: live.closed,
                    connected: !live.neighbors.is_empty(),
                    paired: !self.state.peers.is_empty(),
                    synced: live.synced,
                    waiting: self.waiting,
                    dialing: self.syncing_until.is_some(),
                });
                let error = match state {
                    SyncState::Error => "document sync stopped; restart myarc-sync".to_owned(),
                    SyncState::Offline => live.sync_error.clone().unwrap_or_default(),
                    _ => String::new(),
                };
                (state, error)
            }
        };
        let nearby = self.nearby(&devices);
        let status = Status {
            state,
            node_id,
            devices,
            nearby,
            last_sync_ms: self.state.last_sync_ms,
            error,
        };
        if self.last_status.as_ref() != Some(&status) {
            self.output.emit(&Event::Status(&status))?;
            self.last_status = Some(status);
        }
        Ok(())
    }
}

/// Identifies a write and orders it among others.
fn written(entry: &Entry) -> Delivered {
    Delivered {
        timestamp_us: entry.timestamp(),
        author: entry.author().to_string(),
    }
}

/// An unguessable name for a pairing.
fn session_id() -> Result<String> {
    Ok(format!("{:032x}", u128::from_be_bytes(pair::random()?)))
}

struct Snapshot {
    closed: bool,
    connected: bool,
    paired: bool,
    synced: bool,
    waiting: bool,
    dialing: bool,
}

fn sync_state(now: &Snapshot) -> SyncState {
    match now {
        Snapshot { closed: true, .. } => SyncState::Error,
        Snapshot {
            connected: true,
            synced: true,
            waiting: false,
            ..
        } => SyncState::Synced,
        Snapshot {
            connected: true, ..
        } => SyncState::Syncing,
        Snapshot { paired: false, .. } => SyncState::Idle,
        Snapshot { dialing: true, .. } => SyncState::Syncing,
        _ => SyncState::Offline,
    }
}

/// Parses a ticket. Errors never quote it, because it holds the write key.
fn parse_ticket(ticket: &str, me: EndpointId) -> Result<DocTicket> {
    let ticket = ticket.trim();
    ensure!(ticket.len() <= MAX_TICKET_BYTES, "the ticket is too long");
    let Ok(mut ticket) = ticket.parse::<DocTicket>() else {
        bail!("the ticket is not valid");
    };
    ensure!(
        matches!(ticket.capability, Capability::Write(_)),
        "the ticket only allows reading"
    );
    ensure!(
        ticket.nodes.len() <= MAX_PEERS,
        "the ticket names too many devices"
    );
    ticket.nodes.retain(|node: &EndpointAddr| node.id != me);
    ensure!(
        !ticket.nodes.is_empty(),
        "the ticket was exported by this device"
    );
    Ok(ticket)
}

/// Parses another device's record, which any paired device could have written.
fn parse_device(id: &str, bytes: &[u8]) -> Option<Device> {
    let record: DeviceRecord = serde_json::from_slice(bytes).ok()?;
    let known_os = matches!(record.os.as_str(), "macos" | "linux");
    (record.node_id == id && known_os).then(|| Device {
        node_id: record.node_id,
        name: clean_name(&record.name),
        os: record.os,
        updated_ms: record.updated_ms,
        is_self: false,
        is_main: false,
    })
}

/// Parses the main device record, which any paired device could have written.
/// One from the future would outlast every later choice, so it doesn't count.
fn parse_main(bytes: &[u8], now_ms: u64) -> Option<MainRecord> {
    let record: MainRecord = serde_json::from_slice(bytes).ok()?;
    let latest = now_ms.saturating_add(MAX_CLOCK_SKEW_MS);
    (1..=latest)
        .contains(&record.replace_epoch)
        .then_some(record)
}

/// Drops control characters and limits the length.
pub fn clean_name(name: &str) -> String {
    let name: String = name.chars().filter(|c| !c.is_control()).collect();
    name.trim().chars().take(MAX_NAME_CHARS).collect()
}

#[cfg(test)]
mod tests {
    use iroh::SecretKey;
    use iroh_docs::NamespaceSecret;

    use super::*;

    #[test]
    fn tickets_are_validated_without_being_quoted() {
        let me = SecretKey::from_bytes(&[1; 32]).public();
        let other = EndpointAddr::new(SecretKey::from_bytes(&[2; 32]).public());
        let secret = NamespaceSecret::from_bytes(&[3; 32]);
        let write = Capability::Write(secret.clone());
        let ticket = |capability: &Capability, nodes: Vec<EndpointAddr>| {
            DocTicket::new(capability.clone(), nodes).to_string()
        };
        let good = ticket(&write, vec![EndpointAddr::new(me), other.clone()]);
        assert_eq!(
            parse_ticket(&format!(" {good}\n"), me).unwrap().nodes,
            std::slice::from_ref(&other)
        );

        let read = Capability::Read(secret.id());
        for bad in [
            ticket(&read, vec![other.clone()]),
            ticket(&write, vec![EndpointAddr::new(me)]),
            ticket(&write, vec![other; MAX_PEERS + 1]),
            good[..good.len() - 9].to_owned(),
            "doc".to_owned(),
            String::new(),
            "a".repeat(MAX_TICKET_BYTES + 1),
        ] {
            let error = format!("{:#}", parse_ticket(&bad, me).unwrap_err());
            assert!(bad.len() < 9 || !error.contains(&bad[..9]), "{error}");
        }
    }

    #[test]
    fn device_records_are_checked() {
        let record = |id: &str, os: &str| {
            format!(r#"{{"node_id":"{id}","name":" a\u0007b ","os":"{os}","updated_ms":5}}"#)
        };
        let device = parse_device("x", record("x", "linux").as_bytes()).unwrap();
        assert_eq!((device.name.as_str(), device.is_self), ("ab", false));
        assert!(parse_device("x", record("y", "linux").as_bytes()).is_none());
        assert!(parse_device("x", record("x", "beos").as_bytes()).is_none());
        assert!(parse_device("x", b"\xff").is_none());
        assert_eq!(clean_name(&"é".repeat(500)).chars().count(), MAX_NAME_CHARS);
    }

    #[test]
    fn main_device_records_are_checked() {
        let id = SecretKey::from_bytes(&[1; 32]).public();
        let record = |id: &str, epoch: &str| {
            format!(r#"{{"node_id":"{id}","replace_epoch":{epoch},"updated_ms":5}}"#)
        };
        let parse = |text: String| parse_main(text.as_bytes(), 1_000);
        let hex = id.to_string();
        assert_eq!(parse(record(&hex, "7")).unwrap().node_id, id);
        for bad in [
            "",
            "nobody",
            &hex[1..],
            &format!("{hex}\\n"),
            &"é".repeat(32),
        ] {
            assert_eq!(parse(record(bad, "7")), None, "{bad}");
        }
        let future = (1_001 + MAX_CLOCK_SKEW_MS).to_string();
        for epoch in ["0", "-1", "0.5", "\"7\"", "18446744073709551615", &future] {
            assert_eq!(parse(record(&hex, epoch)), None, "{epoch}");
        }
        for bad in ["", "{}", "[]", "null"] {
            assert_eq!(parse(bad.to_owned()), None, "{bad}");
        }
        assert_eq!(parse_main(b"\xff", 1_000), None);
    }

    #[test]
    fn states_follow_the_connection() {
        let offline = Snapshot {
            closed: false,
            connected: false,
            paired: true,
            synced: true,
            waiting: false,
            dialing: false,
        };
        assert_eq!(sync_state(&offline), SyncState::Offline);
        let dialing = Snapshot {
            dialing: true,
            ..offline
        };
        assert_eq!(sync_state(&dialing), SyncState::Syncing);
        let connected = Snapshot {
            connected: true,
            ..dialing
        };
        assert_eq!(sync_state(&connected), SyncState::Synced);
        let waiting = Snapshot {
            waiting: true,
            ..connected
        };
        assert_eq!(sync_state(&waiting), SyncState::Syncing);
        let alone = Snapshot {
            connected: false,
            paired: false,
            ..waiting
        };
        assert_eq!(sync_state(&alone), SyncState::Idle);
        let closed = Snapshot {
            closed: true,
            ..alone
        };
        assert_eq!(sync_state(&closed), SyncState::Error);
    }
}
