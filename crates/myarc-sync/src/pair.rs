//! Pairing with a nearby device by comparing a 6-digit code on both screens.
//!
//! Both sides derive the code from the TLS session, so a device in the middle
//! would show two different codes. Six digits alone could be brute-forced: an
//! attacker who already knows one code could restart the other handshake until
//! its code matches. So the code also covers two random nonces, and the
//! answering device commits to its nonce before it sees the other one. That
//! leaves an attacker a single one-in-a-million guess per prompt.

use std::sync::Arc;
use std::time::Duration;

use anyhow::{Result, anyhow, bail, ensure};
use iroh::endpoint::{Connection, RecvStream, SendStream};
use iroh::protocol::{AcceptError, ProtocolHandler};
use iroh::{Endpoint, EndpointAddr, EndpointId};
use tokio::sync::{Semaphore, mpsc, oneshot};
use tokio::time::{Instant, sleep_until, timeout};

use crate::wire::{
    ALPN, Frame, Hello, Mode, Paired, check_epoch, close, read_frame, too_old, unexpected,
    write_frame,
};

/// How long both users have to answer.
pub const ANSWER_TIMEOUT: Duration = Duration::from_secs(60);
const DIAL_TIMEOUT: Duration = Duration::from_secs(15);
const HANDSHAKE_TIMEOUT: Duration = Duration::from_secs(10);
/// How long the ticket exchange may take, including opening the document.
pub const JOIN_TIMEOUT: Duration = Duration::from_secs(20);
/// Incoming connections served at once. Only one of them reaches the user.
const MAX_INCOMING: usize = 8;
const SAS_LABEL: &[u8] = b"myarc-pair-sas-v1";
const COMMIT_CONTEXT: &str = "myarc-sync 2026-12 pairing nonce commitment v1";
pub const CANCELLED: &str = "Cancelled";

/// What a pairing task asks of the main loop, which owns the document and the
/// output. `key` names the task, so a message from a replaced one is ignored.
pub enum Request {
    /// Another device wants to pair. The answer is a key, or none when busy.
    Admit {
        peer: EndpointId,
        reply: oneshot::Sender<Option<u64>>,
    },
    /// Show the code and ask the user.
    Confirm {
        key: u64,
        peer: EndpointId,
        hello: Hello,
        code: String,
        /// As this device's user sees it.
        mode: Mode,
        answers: mpsc::Sender<bool>,
    },
    /// Hand out a ticket for the active document. Sent only once the other
    /// device is authenticated. Dropping `reply` refuses.
    Grant {
        key: u64,
        reply: oneshot::Sender<String>,
    },
    Join {
        key: u64,
        ticket: String,
        reply: oneshot::Sender<Result<(), String>>,
    },
    /// A code can be used from now on.
    Offered { key: u64 },
    Done {
        key: u64,
        result: Result<Paired, String>,
    },
}

/// The way from a pairing task to the main loop.
#[derive(Debug, Clone)]
pub struct Desk(pub mpsc::Sender<Request>);

impl Desk {
    pub async fn send(&self, request: Request) -> Result<()> {
        self.0.send(request).await.map_err(|_| anyhow!(CANCELLED))
    }

    pub async fn grant(&self, key: u64) -> Result<String> {
        let (reply, ticket) = oneshot::channel();
        self.send(Request::Grant { key, reply }).await?;
        ticket.await.map_err(|_| anyhow!(CANCELLED))
    }

    pub async fn join(&self, key: u64, ticket: String) -> Result<()> {
        let (reply, joined) = oneshot::channel();
        self.send(Request::Join { key, ticket, reply }).await?;
        let joined = joined.await.map_err(|_| anyhow!(CANCELLED))?;
        joined.map_err(|error| anyhow!(error))
    }

    pub async fn done(&self, key: u64, result: Result<Paired>) {
        let result = result.map_err(|error| format!("{error:#}"));
        self.send(Request::Done { key, result }).await.ok();
    }
}

/// Answers devices that want to pair with this one.
#[derive(Debug)]
pub struct PairHandler {
    me: EndpointId,
    name: String,
    os: &'static str,
    desk: Desk,
    slots: Arc<Semaphore>,
}

impl PairHandler {
    pub fn new(me: EndpointId, name: String, os: &'static str, desk: Desk) -> Self {
        Self {
            me,
            name,
            os,
            desk,
            slots: Arc::new(Semaphore::new(MAX_INCOMING)),
        }
    }
}

impl ProtocolHandler for PairHandler {
    async fn accept(&self, connection: Connection) -> Result<(), AcceptError> {
        if let Ok(_slot) = self.slots.try_acquire() {
            let hello = Hello {
                name: self.name.clone(),
                os: self.os.to_owned(),
            };
            incoming(&connection, self.me, hello, &self.desk, ANSWER_TIMEOUT).await;
        }
        Ok(())
    }
}

/// Connects to a nearby device and pairs with it.
pub async fn outgoing(
    endpoint: Endpoint,
    peer: EndpointAddr,
    hello: Hello,
    mode: Mode,
    desk: Desk,
    key: u64,
    limit: Duration,
) {
    let attempt = async {
        let Ok(Ok(connection)) = timeout(DIAL_TIMEOUT, endpoint.connect(peer, ALPN)).await else {
            bail!("cannot reach the other device");
        };
        let greeted = timeout(HANDSHAKE_TIMEOUT, async {
            let (mut send, mut recv) = connection.open_bi().await?;
            let greeting = Frame::Hello {
                hello,
                mode: Some(mode),
            };
            write_frame(&mut send, &greeting).await?;
            let theirs = match read_frame(&mut recv).await? {
                Frame::Hello {
                    hello,
                    mode: echoed,
                } => {
                    match echoed {
                        Some(echoed) => ensure!(echoed == mode.flipped(), unexpected()),
                        None => ensure!(mode == Mode::Merge, too_old()),
                    }
                    hello.checked().ok_or_else(unexpected)?
                }
                Frame::Busy => bail!("the other device is busy pairing"),
                _ => return Err(unexpected()),
            };
            let code = compare_as_initiator(&connection, endpoint.id(), &mut send, &mut recv);
            let code = code.await?;
            anyhow::Ok((send, recv, theirs, code))
        });
        let (send, recv, theirs, code) = greeted.await.map_err(|_| timed_out())??;
        let session = Session {
            connection: &connection,
            desk: &desk,
            key,
            initiator: true,
            mode,
            limit,
        };
        session.run(send, recv, theirs, code).await
    };
    let result = attempt.await;
    desk.done(key, result).await;
}

async fn incoming(
    connection: &Connection,
    me: EndpointId,
    hello: Hello,
    desk: &Desk,
    limit: Duration,
) {
    let opened = timeout(HANDSHAKE_TIMEOUT, async {
        let (send, mut recv) = connection.accept_bi().await?;
        match read_frame(&mut recv).await? {
            Frame::Hello { hello, mode } => {
                let theirs = hello.checked().ok_or_else(unexpected)?;
                Ok((send, recv, theirs, mode.unwrap_or_default().flipped()))
            }
            _ => Err(unexpected()),
        }
    });
    let Ok(Ok((mut send, mut recv, theirs, mode))) = opened.await else {
        return;
    };
    let (reply, admitted) = oneshot::channel();
    let peer = connection.remote_id();
    if desk.send(Request::Admit { peer, reply }).await.is_err() {
        return;
    }
    let Ok(Some(key)) = admitted.await else {
        write_frame(&mut send, &Frame::Busy).await.ok();
        close(connection, send).await;
        return;
    };
    let attempt = async {
        let greeted = timeout(HANDSHAKE_TIMEOUT, async {
            let greeting = Frame::Hello {
                hello,
                mode: Some(mode),
            };
            write_frame(&mut send, &greeting).await?;
            compare_as_responder(connection, me, &mut send, &mut recv).await
        });
        let code = greeted.await.map_err(|_| timed_out())??;
        let session = Session {
            connection,
            desk,
            key,
            initiator: false,
            mode,
            limit,
        };
        session.run(send, recv, theirs, code).await
    };
    let result = attempt.await;
    desk.done(key, result).await;
}

async fn compare_as_initiator(
    connection: &Connection,
    me: EndpointId,
    send: &mut SendStream,
    recv: &mut RecvStream,
) -> Result<String> {
    let Frame::Commit { hash } = read_frame(recv).await? else {
        return Err(unexpected());
    };
    let mine = random()?;
    write_frame(send, &Frame::Nonce { nonce: mine }).await?;
    let Frame::Nonce { nonce: theirs } = read_frame(recv).await? else {
        return Err(unexpected());
    };
    ensure!(
        commitment(&theirs) == hash,
        "the other device failed the security check"
    );
    comparison_code(connection, me, &mine, &theirs)
}

async fn compare_as_responder(
    connection: &Connection,
    me: EndpointId,
    send: &mut SendStream,
    recv: &mut RecvStream,
) -> Result<String> {
    let mine = random()?;
    let hash = commitment(&mine);
    write_frame(send, &Frame::Commit { hash }).await?;
    let Frame::Nonce { nonce: theirs } = read_frame(recv).await? else {
        return Err(unexpected());
    };
    write_frame(send, &Frame::Nonce { nonce: mine }).await?;
    comparison_code(connection, me, &theirs, &mine)
}

fn commitment(nonce: &[u8; 32]) -> [u8; 32] {
    blake3::derive_key(COMMIT_CONTEXT, nonce)
}

/// Fresh random bytes from the operating system.
pub fn random<const N: usize>() -> Result<[u8; N]> {
    let mut bytes = [0; N];
    getrandom::fill(&mut bytes).map_err(|_| anyhow!("no random numbers available"))?;
    Ok(bytes)
}

/// Six digits bound to the TLS session, both device ids and both nonces.
fn comparison_code(
    connection: &Connection,
    me: EndpointId,
    initiator_nonce: &[u8; 32],
    responder_nonce: &[u8; 32],
) -> Result<String> {
    let mut ids = [me, connection.remote_id()];
    ids.sort();
    let context = [
        &ids[0].as_bytes()[..],
        ids[1].as_bytes(),
        initiator_nonce,
        responder_nonce,
    ]
    .concat();
    let mut bytes = [0; 8];
    connection
        .export_keying_material(&mut bytes, SAS_LABEL, &context)
        .map_err(|_| anyhow!("cannot derive the pairing code"))?;
    Ok(format_code(u64::from_be_bytes(bytes)))
}

fn format_code(value: u64) -> String {
    let digits = value % 1_000_000;
    format!("{:03} {:03}", digits / 1000, digits % 1000)
}

fn timed_out() -> anyhow::Error {
    anyhow!("Timed out")
}

/// A connection whose code is ready to be compared.
struct Session<'a> {
    connection: &'a Connection,
    desk: &'a Desk,
    key: u64,
    initiator: bool,
    /// As this device's user sees it.
    mode: Mode,
    limit: Duration,
}

impl Session<'_> {
    /// Asks the user, exchanges the answers and, if both accept, the ticket.
    async fn run(
        &self,
        mut send: SendStream,
        recv: RecvStream,
        theirs: Hello,
        code: String,
    ) -> Result<Paired> {
        let name = theirs.name.clone();
        let result = self.agree(&mut send, recv, theirs, code).await;
        close(self.connection, send).await;
        result.map(|replace_epoch| Paired {
            peer: Some(self.connection.remote_id()),
            name,
            mode: self.mode,
            replace_epoch,
        })
    }

    /// Returns the epoch both devices use.
    async fn agree(
        &self,
        send: &mut SendStream,
        recv: RecvStream,
        hello: Hello,
        code: String,
    ) -> Result<u64> {
        let (answers, mut answered) = mpsc::channel(4);
        let confirm = Request::Confirm {
            key: self.key,
            peer: self.connection.remote_id(),
            hello,
            code,
            mode: self.mode,
            answers,
        };
        self.desk.send(confirm).await?;
        let deadline = Instant::now() + self.limit;
        let (mut mine, mut theirs) = (false, false);
        // Kept across loop turns, because a half-read message can't be dropped.
        let mut next = Box::pin(next_frame(recv));
        while !(mine && theirs) {
            tokio::select! {
                answer = answered.recv() => match answer {
                    Some(true) if !mine => {
                        write_frame(send, &Frame::Verdict { accept: true }).await?;
                        mine = true;
                    }
                    _ => {
                        write_frame(send, &Frame::Verdict { accept: false }).await.ok();
                        bail!(CANCELLED);
                    }
                },
                (recv, frame) = &mut next => {
                    match frame? {
                        Frame::Verdict { accept: true } if !theirs => theirs = true,
                        Frame::Verdict { accept: false } => bail!(CANCELLED),
                        _ => return Err(unexpected()),
                    }
                    next = Box::pin(next_frame(recv));
                }
                () = sleep_until(deadline) => {
                    write_frame(send, &Frame::Verdict { accept: false }).await.ok();
                    return Err(timed_out());
                }
            }
        }
        let exchange = async {
            if self.initiator {
                let ticket = match self.desk.grant(self.key).await {
                    Ok(ticket) => ticket,
                    Err(err) => {
                        write_frame(send, &Frame::Verdict { accept: false })
                            .await
                            .ok();
                        return Err(err);
                    }
                };
                let replace_epoch = self.mode.new_epoch();
                let frame = Frame::Ticket {
                    ticket,
                    replace_epoch,
                };
                write_frame(send, &frame).await?;
                match next.await.1? {
                    Frame::Joined { ok: true } => Ok(replace_epoch),
                    Frame::Joined { ok: false } => bail!("the other device could not join"),
                    Frame::Verdict { accept: false } => bail!(CANCELLED),
                    _ => Err(unexpected()),
                }
            } else {
                let (ticket, replace_epoch) = match next.await.1? {
                    Frame::Ticket {
                        ticket,
                        replace_epoch,
                    } => (ticket, replace_epoch),
                    Frame::Verdict { accept: false } => bail!(CANCELLED),
                    _ => return Err(unexpected()),
                };
                check_epoch(self.mode, replace_epoch)?;
                let joined = self.desk.join(self.key, ticket).await;
                let ok = joined.is_ok();
                write_frame(send, &Frame::Joined { ok }).await.ok();
                joined.map(|()| replace_epoch)
            }
        };
        timeout(JOIN_TIMEOUT, exchange)
            .await
            .map_err(|_| timed_out())?
    }
}

async fn next_frame(mut recv: RecvStream) -> (RecvStream, Result<Frame>) {
    let frame = read_frame(&mut recv).await;
    (recv, frame)
}

#[cfg(test)]
mod tests {
    use iroh::endpoint::presets;

    use super::*;

    async fn endpoint() -> Endpoint {
        Endpoint::builder(presets::Minimal)
            .alpns(vec![ALPN.to_vec()])
            .bind()
            .await
            .unwrap()
    }

    fn hello(name: &str) -> Hello {
        Hello {
            name: name.into(),
            os: "linux".into(),
        }
    }

    async fn confirm(requests: &mut mpsc::Receiver<Request>) -> (String, mpsc::Sender<bool>) {
        loop {
            match requests.recv().await.unwrap() {
                Request::Admit { reply, .. } => reply.send(Some(2)).unwrap(),
                Request::Confirm { code, answers, .. } => return (code, answers),
                _ => panic!("unexpected request"),
            }
        }
    }

    async fn failure(requests: &mut mpsc::Receiver<Request>) -> String {
        match requests.recv().await.unwrap() {
            Request::Done { result, .. } => result.unwrap_err(),
            _ => panic!("a ticket was requested"),
        }
    }

    #[tokio::test]
    async fn an_unanswered_request_times_out_without_a_ticket() {
        let (a, b) = (endpoint().await, endpoint().await);
        let (desk_a, mut asks_a) = mpsc::channel(4);
        let (desk_b, mut asks_b) = mpsc::channel(4);
        let limit = Duration::from_millis(700);
        tokio::spawn(outgoing(
            a.clone(),
            b.addr(),
            hello("A"),
            Mode::Merge,
            Desk(desk_a),
            1,
            limit,
        ));
        let me = b.id();
        let acceptor = b.clone();
        tokio::spawn(async move {
            let connection = acceptor.accept().await.unwrap().await.unwrap();
            incoming(&connection, me, hello("B"), &Desk(desk_b), limit * 20).await;
        });
        let ((code_a, answers_a), (code_b, _answers_b)) =
            tokio::join!(confirm(&mut asks_a), confirm(&mut asks_b));
        assert_eq!(code_a, code_b);
        // One side accepts and the other never answers.
        answers_a.send(true).await.unwrap();
        assert_eq!(failure(&mut asks_a).await, "Timed out");
        assert_eq!(failure(&mut asks_b).await, CANCELLED);
    }

    #[tokio::test]
    async fn a_nonce_that_breaks_its_commitment_is_refused() {
        let (a, b) = (endpoint().await, endpoint().await);
        let (desk, mut asks) = mpsc::channel(4);
        let limit = Duration::from_secs(5);
        let peer = b.addr();
        tokio::spawn(outgoing(
            a.clone(),
            peer,
            hello("A"),
            Mode::Merge,
            Desk(desk),
            1,
            limit,
        ));
        let connection = b.accept().await.unwrap().await.unwrap();
        let (mut send, mut recv) = connection.accept_bi().await.unwrap();
        read_frame(&mut recv).await.unwrap();
        for frame in [
            Frame::Hello {
                hello: hello("B"),
                mode: Some(Mode::Merge),
            },
            Frame::Commit { hash: [1; 32] },
            Frame::Nonce { nonce: [2; 32] },
        ] {
            write_frame(&mut send, &frame).await.unwrap();
        }
        let error = failure(&mut asks).await;
        assert_eq!(error, "the other device failed the security check");
    }

    #[tokio::test]
    async fn an_older_device_can_merge_but_not_replace() {
        for (mode, answer) in [
            (Mode::Merge, None),
            (Mode::PreferSelf, None),
            (Mode::PreferSelf, Some(Mode::PreferSelf)),
        ] {
            let (a, b) = (endpoint().await, endpoint().await);
            let (desk, mut asks) = mpsc::channel(4);
            let limit = Duration::from_secs(5);
            let (peer, desk) = (b.addr(), Desk(desk));
            tokio::spawn(outgoing(a.clone(), peer, hello("A"), mode, desk, 1, limit));
            let connection = b.accept().await.unwrap().await.unwrap();
            let (mut send, mut recv) = connection.accept_bi().await.unwrap();
            read_frame(&mut recv).await.unwrap();
            // Without a mode, this is what an older version sends.
            let greeting = Frame::Hello {
                hello: hello("B"),
                mode: answer,
            };
            write_frame(&mut send, &greeting).await.unwrap();
            if mode == Mode::Merge {
                compare_as_responder(&connection, b.id(), &mut send, &mut recv)
                    .await
                    .unwrap();
                confirm(&mut asks).await;
            } else {
                let expected = answer.map_or_else(too_old, |_| unexpected());
                assert_eq!(failure(&mut asks).await, expected.to_string());
            }
        }
    }

    #[test]
    fn codes_have_six_digits() {
        assert_eq!(format_code(0), "000 000");
        assert_eq!(format_code(7_482_917), "482 917");
        assert_eq!(format_code(1_000_042), "000 042");
    }
}
