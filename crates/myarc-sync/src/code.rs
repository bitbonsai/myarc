//! Pairing with a distant device by typing a short code, like `42-coral-pine`.
//!
//! The number picks a meeting point: an endpoint whose key anyone can derive
//! from it. The whole code is the password of a SPAKE2 exchange held there, so
//! watching the exchange, or even running the meeting point, reveals nothing
//! that could be tested against a list of codes. An attacker has to guess in a
//! live exchange, and [`MAX_WRONG`] wrong guesses end the code. The proofs also
//! cover the TLS session, so nobody can relay one.
//!
//! Meeting points talk through relays only. Neither side shows its IP address
//! before the other one has proven that it knows the code.

use std::time::Duration;

use anyhow::{Result, anyhow, bail};
use iroh::endpoint::{Connection, Incoming, RecvStream, SendStream};
use iroh::{Endpoint, EndpointAddr, RelayUrl, SecretKey};
use spake2::{Ed25519Group, Identity, Password, Spake2};
use tokio::task::JoinSet;
use tokio::time::{Instant, sleep, sleep_until, timeout};

use crate::node::builder;
use crate::pair::{Desk, JOIN_TIMEOUT, Request, random};
use crate::wire::{ALPN, Frame, close, read_frame, unexpected, write_frame};
use crate::words::WORDS;

/// How long a code works.
pub const CODE_TTL: Duration = Duration::from_secs(120);
/// Wrong guesses that end a code.
const MAX_WRONG: usize = 3;
/// Exchanges at a meeting point that may run at once.
const MAX_GUESTS: usize = 4;
const RELAY_TIMEOUT: Duration = Duration::from_secs(10);
const EXCHANGE_TIMEOUT: Duration = Duration::from_secs(10);
/// How long to look for the meeting point. Its address may still be spreading.
const SEARCH_TIMEOUT: Duration = Duration::from_secs(20);
const DIAL_TIMEOUT: Duration = Duration::from_secs(6);
const DIAL_PAUSE: Duration = Duration::from_secs(1);
/// A SPAKE2 message: a side marker and a curve point.
const PAKE_BYTES: usize = 33;
const MEETING_CONTEXT: &str = "myarc-sync 2026-12 code meeting point v1";
const PROOF_CONTEXT: &str = "myarc-sync 2026-12 code proof v1";
const EXPORT_LABEL: &[u8] = b"myarc-pair-code-v1";

/// A pairing code. No `Debug`, so it can't end up in a message by accident.
#[derive(Clone, PartialEq, Eq)]
pub struct Code {
    number: u8,
    words: [&'static str; 2],
}

impl Code {
    pub fn generate() -> Result<Self> {
        loop {
            let [number, first, second] = random()?;
            // Skipping the uneven rest keeps all 90 numbers equally likely.
            if number < 180 {
                return Ok(Self {
                    number: 10 + number % 90,
                    words: [WORDS[usize::from(first)], WORDS[usize::from(second)]],
                });
            }
        }
    }

    /// Reads a typed code, whatever its case and separators.
    pub fn parse(text: &str) -> Option<Self> {
        if text.len() > 64 {
            return None;
        }
        let text = text.to_ascii_lowercase();
        let mut parts = text
            .split(|c: char| !c.is_ascii_alphanumeric())
            .filter(|part| !part.is_empty());
        let number = parts.next()?.parse().ok()?;
        let mut word = || {
            let part = parts.next()?;
            WORDS.iter().find(|word| **word == part).copied()
        };
        let words = [word()?, word()?];
        ((10..100).contains(&number) && parts.next().is_none()).then_some(Self { number, words })
    }

    pub fn text(&self) -> String {
        format!("{}-{}-{}", self.number, self.words[0], self.words[1])
    }

    fn meeting_key(&self) -> SecretKey {
        SecretKey::from_bytes(&blake3::derive_key(MEETING_CONTEXT, &[self.number]))
    }

    fn start(&self, side: Side) -> (Spake2<Ed25519Group>, Vec<u8>) {
        let password = Password::new(self.text());
        let guest = Identity::new(b"myarc-pair-code-guest");
        let host = Identity::new(b"myarc-pair-code-host");
        match side {
            Side::Guest => Spake2::start_a(&password, &guest, &host),
            Side::Host => Spake2::start_b(&password, &guest, &host),
        }
    }
}

#[derive(Clone, Copy)]
enum Side {
    Guest,
    Host,
}

/// What each side sends to prove that it knows the code. Comparing two
/// [`blake3::Hash`]es takes the same time wherever they differ.
struct Proofs {
    guest: blake3::Hash,
    host: blake3::Hash,
}

fn proofs(connection: &Connection, pake: Spake2<Ed25519Group>, message: &[u8]) -> Result<Proofs> {
    if message.len() != PAKE_BYTES {
        return Err(unexpected());
    }
    let shared = pake.finish(message).map_err(|_| unexpected())?;
    let mut session = [0; 32];
    connection
        .export_keying_material(&mut session, EXPORT_LABEL, b"")
        .map_err(|_| anyhow!("cannot secure the connection"))?;
    let key = blake3::derive_key(PROOF_CONTEXT, &[&shared[..], &session].concat());
    Ok(Proofs {
        guest: blake3::keyed_hash(&key, b"guest"),
        host: blake3::keyed_hash(&key, b"host"),
    })
}

/// Offers `code` until someone uses it, it expires, or too many guesses fail.
pub async fn offer(code: Code, relay: Option<RelayUrl>, ttl: Duration, desk: Desk, key: u64) {
    let result = async {
        let endpoint = open(relay.as_ref(), Some(code.meeting_key())).await?;
        desk.send(Request::Offered { key }).await?;
        let result = host(&endpoint, &code, ttl, &desk, key).await;
        // Closing says goodbye to the relay, which nobody has to wait for.
        tokio::spawn(async move { endpoint.close().await });
        result
    };
    let result = result.await;
    desk.done(key, result.map(|()| String::new())).await;
}

/// Opens a temporary endpoint that is reachable through a relay only.
async fn open(relay: Option<&RelayUrl>, key: Option<SecretKey>) -> Result<Endpoint> {
    let endpoint = builder(relay)
        .secret_key(key.unwrap_or_else(SecretKey::generate))
        .alpns(vec![ALPN.to_vec()])
        .clear_ip_transports()
        .bind()
        .await
        .map_err(|_| anyhow!("cannot open a pairing connection"))?;
    if timeout(RELAY_TIMEOUT, endpoint.online()).await.is_err() {
        tokio::spawn(async move { endpoint.close().await });
        bail!("cannot reach a relay; check the internet connection");
    }
    Ok(endpoint)
}

/// A device at the meeting point that has sent its proof.
struct Guest {
    connection: Connection,
    send: SendStream,
    recv: RecvStream,
    proofs: Proofs,
    mac: [u8; 32],
}

async fn host(
    endpoint: &Endpoint,
    code: &Code,
    ttl: Duration,
    desk: &Desk,
    key: u64,
) -> Result<()> {
    let deadline = Instant::now() + ttl;
    let mut guests = JoinSet::new();
    let mut wrong = 0;
    loop {
        let mut guest = tokio::select! {
            () = sleep_until(deadline) => bail!("the code has expired"),
            Some(incoming) = endpoint.accept(), if guests.len() < MAX_GUESTS => {
                guests.spawn(timeout(EXCHANGE_TIMEOUT, greet(incoming, code.clone())));
                continue;
            }
            Some(done) = guests.join_next() => match done {
                Ok(Ok(Ok(guest))) => guest,
                _ => continue,
            },
        };
        // Proofs are judged one at a time, so parallel guesses all count.
        if guest.proofs.guest != guest.mac {
            wrong += 1;
            write_frame(&mut guest.send, &Frame::Refused).await.ok();
            let goodbye = async move { close(&guest.connection, guest.send).await };
            if wrong >= MAX_WRONG {
                // The endpoint closes next, which would cut off the refusal.
                goodbye.await;
                bail!("too many wrong codes");
            }
            tokio::spawn(goodbye);
            continue;
        }
        let ticket = desk.grant(key).await?;
        let mac = *guest.proofs.host.as_bytes();
        write_frame(&mut guest.send, &Frame::Welcome { mac, ticket }).await?;
        let joined = timeout(JOIN_TIMEOUT, read_frame(&mut guest.recv)).await;
        close(&guest.connection, guest.send).await;
        return match joined {
            Ok(Ok(Frame::Joined { ok: true })) => Ok(()),
            _ => Err(anyhow!("the other device could not join")),
        };
    }
}

async fn greet(incoming: Incoming, code: Code) -> Result<Guest> {
    let connection = incoming.await?;
    let (mut send, mut recv) = connection.accept_bi().await?;
    let Frame::Pake { message: theirs } = read_frame(&mut recv).await? else {
        return Err(unexpected());
    };
    let (pake, message) = code.start(Side::Host);
    let proofs = proofs(&connection, pake, &theirs)?;
    write_frame(&mut send, &Frame::Pake { message }).await?;
    let Frame::Confirm { mac } = read_frame(&mut recv).await? else {
        return Err(unexpected());
    };
    Ok(Guest {
        connection,
        send,
        recv,
        proofs,
        mac,
    })
}

/// Finds the device that offers `code` and joins its document.
pub async fn join(code: Code, relay: Option<RelayUrl>, desk: Desk, key: u64) {
    let result = async {
        let endpoint = open(relay.as_ref(), None).await?;
        let result = visit(&endpoint, &code, relay, &desk, key).await;
        tokio::spawn(async move { endpoint.close().await });
        result
    };
    let result = result.await;
    desk.done(key, result.map(|()| String::new())).await;
}

async fn visit(
    endpoint: &Endpoint,
    code: &Code,
    relay: Option<RelayUrl>,
    desk: &Desk,
    key: u64,
) -> Result<()> {
    let mut address = EndpointAddr::new(code.meeting_key().public());
    // A custom relay comes without address lookup, so both devices meet there.
    if let Some(relay) = relay {
        address = address.with_relay_url(relay);
    }
    let search = async {
        loop {
            let dial = endpoint.connect(address.clone(), ALPN);
            if let Ok(Ok(connection)) = timeout(DIAL_TIMEOUT, dial).await {
                return connection;
            }
            sleep(DIAL_PAUSE).await;
        }
    };
    let Ok(connection) = timeout(SEARCH_TIMEOUT, search).await else {
        bail!("no device found for this code; it may have expired");
    };
    let Ok(introduced) = timeout(EXCHANGE_TIMEOUT, introduce(&connection, code)).await else {
        bail!("the other device did not answer");
    };
    let (mut send, ticket) = introduced?;
    let joined = desk.join(key, ticket).await;
    let ok = joined.is_ok();
    write_frame(&mut send, &Frame::Joined { ok }).await.ok();
    close(&connection, send).await;
    joined
}

/// Proves knowledge of the code and returns the ticket from a host that did too.
async fn introduce(connection: &Connection, code: &Code) -> Result<(SendStream, String)> {
    let (mut send, mut recv) = connection.open_bi().await?;
    let (pake, message) = code.start(Side::Guest);
    write_frame(&mut send, &Frame::Pake { message }).await?;
    let Frame::Pake { message } = read_frame(&mut recv).await? else {
        return Err(unexpected());
    };
    let proofs = proofs(connection, pake, &message)?;
    let mac = *proofs.guest.as_bytes();
    write_frame(&mut send, &Frame::Confirm { mac }).await?;
    match read_frame(&mut recv).await? {
        Frame::Welcome { mac, ticket } if proofs.host == mac => Ok((send, ticket)),
        Frame::Welcome { .. } | Frame::Refused => bail!("the code is not correct"),
        _ => Err(unexpected()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn codes_survive_sloppy_typing() {
        let code = Code::parse("42-coral-pine").unwrap();
        assert_eq!(code.text(), "42-coral-pine");
        for text in [" 42 Coral  Pine\n", "42coral pine", "42.CORAL.PINE"] {
            let parsed = Code::parse(text);
            assert_eq!(parsed.is_some(), text != "42coral pine", "{text}");
            assert!(parsed.is_none_or(|parsed| parsed == code));
        }
        for bad in [
            "",
            "42",
            "42-coral",
            "9-coral-pine",
            "100-coral-pine",
            "42-coral-pine-fox",
            "42-coral-qwerty",
            "é-coral-pine",
            &"4".repeat(1000),
        ] {
            assert!(Code::parse(bad).is_none(), "{bad}");
        }
        for _ in 0..200 {
            let code = Code::generate().unwrap();
            assert!(Code::parse(&code.text()) == Some(code));
        }
    }

    #[test]
    fn words_are_distinct_and_typeable() {
        assert!(WORDS.is_sorted_by(|a, b| a < b));
        for word in WORDS {
            assert!((3..=8).contains(&word.len()));
            assert!(word.bytes().all(|byte| byte.is_ascii_lowercase()));
        }
    }
}
