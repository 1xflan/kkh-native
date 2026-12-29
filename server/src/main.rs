//! Local stand-in for the discontinued game server. Listens on loopback only.
mod wallet;

use serde_json::{json, Value};
use std::io::{BufRead, BufReader, Read, Write};
use std::net::{TcpListener, TcpStream};
use std::path::PathBuf;
use std::sync::{Arc, Mutex};
use std::time::{SystemTime, UNIX_EPOCH};

use wallet::Wallet;

const OK: &str = "200 OK";
const NOT_FOUND: &str = "404 Not Found";
const MAX_BODY: usize = 64 << 20;

struct Request {
    method: String,
    path: String,
    body: Vec<u8>,
    close: bool,
}

fn bad(msg: &str) -> std::io::Error {
    std::io::Error::new(std::io::ErrorKind::InvalidData, msg.to_string())
}

fn read_request(r: &mut BufReader<TcpStream>) -> std::io::Result<Option<Request>> {
    let mut line = String::new();
    if r.read_line(&mut line)? == 0 {
        return Ok(None);
    }
    let mut parts = line.split_whitespace();
    let method = parts.next().unwrap_or("").to_string();
    let path = parts.next().unwrap_or("/").to_string();
    let (mut len, mut chunked, mut close) = (0usize, false, false);
    loop {
        let mut h = String::new();
        if r.read_line(&mut h)? == 0 {
            return Err(bad("truncated headers"));
        }
        let h = h.trim_end();
        if h.is_empty() {
            break;
        }
        let Some((k, v)) = h.split_once(':') else { continue };
        let v = v.trim();
        match k.to_ascii_lowercase().as_str() {
            "content-length" => len = v.parse().map_err(|_| bad("bad length"))?,
            "transfer-encoding" => chunked = v.eq_ignore_ascii_case("chunked"),
            "connection" => close = v.eq_ignore_ascii_case("close"),
            "expect" => r.get_mut().write_all(b"HTTP/1.1 100 Continue\r\n\r\n")?,
            _ => {}
        }
    }
    let mut body = Vec::new();
    if chunked {
        loop {
            let mut size = String::new();
            r.read_line(&mut size)?;
            let n = usize::from_str_radix(size.trim().split(';').next().unwrap_or(""), 16)
                .map_err(|_| bad("bad chunk"))?;
            if n > MAX_BODY || body.len() + n > MAX_BODY {
                return Err(bad("body too large"));
            }
            let start = body.len();
            body.resize(start + n, 0);
            r.read_exact(&mut body[start..])?;
            let mut crlf = String::new();
            r.read_line(&mut crlf)?;
            if n == 0 {
                break;
            }
        }
    } else {
        if len > MAX_BODY {
            return Err(bad("body too large"));
        }
        body.resize(len, 0);
        r.read_exact(&mut body)?;
    }
    Ok(Some(Request { method, path, body, close }))
}

fn now() -> u64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_secs()).unwrap_or(0)
}

/// Fixed replies for online-only features. Ok is HTTP 200, Err is a 404 carrying the
/// game's own error code, which it handles as a normal answer rather than an outage.
fn fixed(parts: &[&str]) -> Option<Result<Value, &'static str>> {
    let reward = |logins: u32| json!({"client_reward_string": "", "num_logins": logins});
    Some(match parts {
        ["kkh", "pub", "attestation", "status"] => Ok(json!({
            "enforcement_level": "none", "nonce": "", "validated": true, "expiry": now() + 31_536_000
        })),
        ["kkh", "pub", "squads", "settings"] => Ok(json!({
            "squad_max_size": 20, "next_award_time": now() + 86_400, "reward_interval": 86_400,
            "daily_reward_def": [reward(1), reward(2), reward(3)]
        })),
        ["kkh", "pub", "squads", "player_squad"] => Err("kkh:squads:squad_not_found"),
        ["kkh", "pub", "backstage_pass", "status"] => Err("kkh:backstage_pass:no_event_active"),
        // Uploads nobody else will read: the game keeps its real save on the device.
        ["sk", "char_summary", ..] | ["sk", "save", ..] | ["sk", "te", ..]
        | ["sk", "kstar_update", ..] | ["kkh", "pub", "player_actions", "register"]
        | ["kkh", "pub", "iap", "buy"] => Ok(json!(1)),
        ["sk", "currency_collect_iap"] => Ok(json!(1)),
        ["kkh", "pub", "drip_iap", "status"] => Ok(json!([])),
        ["sk", "get_server_const", _] => Ok(json!(0)),
        ["kkh", "pub", "mailbox", "unread", "count"] => Ok(json!(0)),
        ["sk", "currency_player_ticket_status", _, _] => Ok(json!({
            "currency_status": {"purchased_amount": 0, "free_amount": 5, "remaining_time": 0}
        })),
        _ => return None,
    })
}

/// Returns None for calls that are not implemented yet, which become a logged 404.
fn route(req: &Request, wallet: &Mutex<Wallet>) -> Option<(&'static str, String)> {
    let path = req.path.split('?').next().unwrap_or("");
    if path == "/health" {
        return Some((OK, "{\"ok\":true}".into()));
    }
    // Startup check: no packs to download, no remote overrides. Requests for a pack itself fall
    // through to the 404, so the game never saves this reply as if it were the file.
    if path == "/assets" {
        let reply = json!({"u_ts": now(), "consts": [], "asset_list": [], "delayed_packs": []});
        return Some((OK, reply.to_string()));
    }
    let parts: Vec<&str> = path.trim_matches('/').split('/').collect();
    // These replies are read at the top level rather than under "result".
    match parts.as_slice() {
        ["sk", "msg", _] => return Some((OK, json!({"count": 0, "msgs": []}).to_string())),
        ["kkh", "pub", "mailbox", "all", "list"] => {
            return Some((OK, json!({"unread": 0, "result": {"total": 0, "page": {"token": "null", "messages": []}}}).to_string()))
        }
        [_, "v2", "subscription", "game", _, "store", _, "user", _] => return Some((OK, json!({"subscriptions": []}).to_string())),
        _ => {}
    }
    if let Some(reply) = fixed(&parts) {
        return Some(match reply {
            Ok(v) => (OK, json!({ "result": v }).to_string()),
            Err(code) => (NOT_FOUND, json!({"error": {"error_code": code}}).to_string()),
        });
    }
    let body: Value = serde_json::from_slice(&req.body).unwrap_or(Value::Null);
    let mut w = wallet.lock().unwrap_or_else(|e| e.into_inner());
    let result = match parts.as_slice() {
        // Any 200 means "this player may use this device".
        ["sk", "device_limiting"] => Ok(json!(1)),
        ["sk", "currency2_all_balances", _] => Ok(w.all()),
        ["sk", "currency2_balance", _, name] => Ok(json!(w.get(name))),
        ["sk", "currency2_reward", _, name, reward] => w.add(name, wallet::reward_amount(reward)?, &body),
        ["sk", "currency2_spend", _, name, n] => w.spend(name, n.parse().ok()?, &body),
        ["sk", "currency2_reward_multiple", _] => w.add_many(&body),
        ["sk", "currency2_exchange_raw", _] => w.exchange(&body)?,
        _ => return None,
    };
    match result {
        Ok(v) => Some((OK, json!({ "result": v }).to_string())),
        Err(e) => {
            eprintln!("could not save wallet: {e}");
            None
        }
    }
}

fn serve(stream: TcpStream, wallet: &Mutex<Wallet>) -> std::io::Result<()> {
    stream.set_nodelay(true)?;
    let mut out = stream.try_clone()?;
    let mut reader = BufReader::new(stream);
    while let Some(req) = read_request(&mut reader)? {
        let (status, body) = match route(&req, wallet) {
            Some(r) => r,
            None => {
                print!("UNHANDLED ");
                (NOT_FOUND, "{}".to_string())
            }
        };
        let preview: String = String::from_utf8_lossy(&req.body).chars().take(300).collect();
        println!("{} {} {} [{}b] {:?}", &status[..3], req.method, req.path, req.body.len(), preview);
        write!(
            out,
            "HTTP/1.1 {status}\r\nContent-Type: application/json\r\nContent-Length: {}\r\n\r\n{body}",
            body.len()
        )?;
        if req.close {
            break;
        }
    }
    Ok(())
}

fn main() -> std::io::Result<()> {
    let port: u16 = std::env::args().nth(1).and_then(|p| p.parse().ok()).unwrap_or(8377);
    let dir = PathBuf::from(std::env::args().nth(2).unwrap_or_else(|| "data".into()));
    std::fs::create_dir_all(&dir)?;
    let wallet = Arc::new(Mutex::new(Wallet::load(dir.join("wallet.json"))?));
    let listener = TcpListener::bind(("127.0.0.1", port))?;
    println!("listening on 127.0.0.1:{port}");
    for stream in listener.incoming().flatten() {
        let wallet = Arc::clone(&wallet);
        std::thread::spawn(move || {
            if let Err(e) = serve(stream, &wallet) {
                eprintln!("connection: {e}");
            }
        });
    }
    Ok(())
}
