#![forbid(unsafe_code)]
//! `myarc-sync` keeps the workspaces and settings of a browser's Profiles in
//! step across paired devices, peer to peer over iroh.
//!
//! The browser drives it with JSON lines on stdin and reads events from stdout.
//! Diagnostics go to stderr and never include tickets or keys. No `tracing`
//! subscriber is installed, so the iroh crates log nothing.

mod code;
mod helper;
mod lan;
mod node;
mod pair;
mod profile;
mod protocol;
mod state;
mod wire;

use std::path::PathBuf;
use std::process::ExitCode;
use std::time::{Duration, SystemTime, UNIX_EPOCH};

use anyhow::{Context, Result, bail};
use tokio::sync::mpsc;

use crate::helper::{Config, Helper, clean_name};
use crate::protocol::{Line, MAX_BYTES, read_line};
use crate::state::DataDir;

/// The version `--version` reports, set by release builds like the `myarc` CLI.
const VERSION: &str = match option_env!("MYARC_VERSION") {
    Some(version) => version,
    None => concat!(env!("CARGO_PKG_VERSION"), "-dev"),
};
const USAGE: &str = "usage: myarc-sync --data-dir <dir> --device-name <name> \
                     --os <macos|linux> [--relay-url <url>] [--no-lan-discovery | \
                     --lan-port <port>] [--code-ttl <seconds>] [--relay-only]\n       myarc-sync --version";
/// After stdin closes, the process ends by then even if a command hangs. The
/// protocol allows 2 s.
const EXIT_DEADLINE: Duration = Duration::from_millis(1800);

fn main() -> ExitCode {
    let args: Option<Vec<String>> = std::env::args_os()
        .skip(1)
        .map(|arg| arg.into_string().ok())
        .collect();
    let Some(args) = args else {
        eprintln!("myarc-sync: arguments must be UTF-8");
        return ExitCode::from(2);
    };
    if args == ["--version"] {
        println!("myarc-sync {VERSION}");
        return ExitCode::SUCCESS;
    }
    let args = match Args::parse(args) {
        Ok(args) => args,
        Err(err) => {
            eprintln!("myarc-sync: {err:#}\n{USAGE}");
            return ExitCode::from(2);
        }
    };
    match run(args) {
        Ok(()) => ExitCode::SUCCESS,
        Err(err) => {
            eprintln!("myarc-sync: {err:#}");
            ExitCode::FAILURE
        }
    }
}

struct Args {
    data_dir: PathBuf,
    device_name: String,
    os: &'static str,
    relay: Option<iroh::RelayUrl>,
    /// The UDP port for finding nearby devices, or none to stay quiet.
    lan_port: Option<u16>,
    /// How long a pairing code works. Only tests need a shorter time.
    code_ttl: Duration,
    /// Whether to leave out direct connections. Only tests need it, to stand in
    /// for a firewall.
    relay_only: bool,
}

impl Args {
    fn parse(args: Vec<String>) -> Result<Self> {
        let (mut data_dir, mut device_name, mut os, mut relay) = (None, None, None, None);
        let (mut lan_port, mut code_ttl) = (None, None);
        let (mut no_lan, mut relay_only) = (false, false);
        let mut args = args.into_iter();
        while let Some(flag) = args.next() {
            if flag == "--no-lan-discovery" {
                no_lan = true;
                continue;
            }
            if flag == "--relay-only" {
                relay_only = true;
                continue;
            }
            let slot = match flag.as_str() {
                "--data-dir" => &mut data_dir,
                "--device-name" => &mut device_name,
                "--os" => &mut os,
                "--relay-url" => &mut relay,
                "--lan-port" => &mut lan_port,
                "--code-ttl" => &mut code_ttl,
                _ => bail!("unknown argument"),
            };
            let value = args
                .next()
                .with_context(|| format!("{flag} needs a value"))?;
            if slot.replace(value).is_some() {
                bail!("{flag} was given twice");
            }
        }
        let data_dir = data_dir
            .filter(|dir| !dir.is_empty())
            .context("--data-dir is required")?;
        let device_name = clean_name(&device_name.context("--device-name is required")?);
        if device_name.is_empty() {
            bail!("--device-name is empty");
        }
        let os = match os.as_deref() {
            Some("macos") => "macos",
            Some("linux") => "linux",
            _ => bail!("--os must be macos or linux"),
        };
        let lan_port = match lan_port.as_deref().map(str::parse) {
            None => lan::DEFAULT_PORT,
            Some(Ok(port)) if port != 0 && !no_lan => port,
            Some(Ok(_)) if no_lan => bail!("--lan-port needs LAN discovery"),
            Some(_) => bail!("--lan-port must be a port number"),
        };
        let code_ttl = match code_ttl.as_deref().map(str::parse) {
            None => code::CODE_TTL,
            Some(Ok(secs)) if (1..=code::CODE_TTL.as_secs()).contains(&secs) => {
                Duration::from_secs(secs)
            }
            Some(_) => bail!("--code-ttl must be 1 to 120 seconds"),
        };
        Ok(Self {
            data_dir: data_dir.into(),
            device_name,
            os,
            relay: relay.as_deref().map(node::parse_relay).transpose()?,
            lan_port: (!no_lan).then_some(lan_port),
            code_ttl,
            relay_only,
        })
    }
}

fn run(args: Args) -> Result<()> {
    let dir = DataDir::open(&args.data_dir)?;
    let state = dir.load_state()?;
    let runtime = tokio::runtime::Builder::new_multi_thread()
        .enable_all()
        .build()
        .context("cannot start the runtime")?;
    let (sender, receiver) = mpsc::channel(4);
    // A plain thread, because a blocked stdin read would hold up the runtime's
    // own shutdown.
    std::thread::Builder::new()
        .name("stdin".into())
        .spawn(move || read_stdin(&sender))
        .context("cannot start the input thread")?;
    let config = Config {
        dir,
        device_name: args.device_name,
        os: args.os,
        relay: args.relay,
        lan_port: args.lan_port,
        code_ttl: args.code_ttl,
        relay_only: args.relay_only,
    };
    let helper = Helper::new(config, state, std::io::stdout());
    let result = runtime.block_on(helper.run(receiver));
    runtime.shutdown_timeout(Duration::from_millis(100));
    result
}

fn read_stdin(sender: &mpsc::Sender<Line>) {
    let mut stdin = std::io::stdin().lock();
    loop {
        // An unreadable stdin means the browser is gone, like end of input.
        let line = read_line(&mut stdin, MAX_BYTES).unwrap_or(Line::Eof);
        if line == Line::Eof {
            break;
        }
        if sender.blocking_send(line).is_err() {
            return;
        }
    }
    let sender = sender.clone();
    // The queue may be full behind a slow command, so don't wait to send.
    std::thread::spawn(move || sender.blocking_send(Line::Eof));
    std::thread::sleep(EXIT_DEADLINE);
    std::process::exit(0);
}

/// Milliseconds since the Unix epoch.
fn now_ms() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map_or(0, |elapsed| {
            u64::try_from(elapsed.as_millis()).unwrap_or(u64::MAX)
        })
}
