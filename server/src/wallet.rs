//! Premium-currency balances, saved to disk after every change.
use serde_json::{json, Map, Value};
use std::{collections::HashMap, fs, io, io::Write, path::{Path, PathBuf}};

pub struct Wallet {
    path: PathBuf,
    balances: HashMap<String, i64>,
    /// Reply already given for each request nonce, so a retried request is not applied twice.
    seen: HashMap<String, Value>,
}

const MAX: i64 = 2_000_000_000; // the game stores balances as 32-bit integers

fn as_amount(v: &Value) -> Option<i64> {
    v.as_i64().or_else(|| v.as_str()?.parse().ok())
}

/// Rewards arrive as a plain number or as a name ending in one: "12", "diamond_pack_12".
pub fn reward_amount(reward: &str) -> Option<i64> {
    reward.rsplit('_').next()?.parse().ok()
}

enum Read {
    Good(HashMap<String, i64>),
    Damaged,
    Missing,
}

fn read(path: &Path) -> io::Result<Read> {
    match fs::read(path) {
        Ok(bytes) => Ok(serde_json::from_slice(&bytes).map_or(Read::Damaged, Read::Good)),
        Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(Read::Missing),
        Err(e) => Err(e),
    }
}

impl Wallet {
    pub fn load(path: PathBuf) -> io::Result<Self> {
        let backup = path.with_extension("bak");
        let balances = match read(&path)? {
            Read::Good(balances) => balances,
            // Nothing is thrown away: a damaged file is kept under another name.
            Read::Damaged => {
                fs::rename(&path, path.with_extension("damaged"))?;
                match read(&backup)? { Read::Good(balances) => balances, _ => HashMap::new() }
            }
            Read::Missing => match read(&backup)? { Read::Good(balances) => balances, _ => HashMap::new() },
        };
        Ok(Self { path, balances, seen: HashMap::new() })
    }

    fn save(&self) -> io::Result<()> {
        let tmp = self.path.with_extension("tmp");
        let mut file = fs::File::create(&tmp)?;
        file.write_all(&serde_json::to_vec_pretty(&self.balances)?)?;
        file.sync_all()?; // or a power cut could leave an empty file under the final name
        drop(file);
        if self.path.exists() {
            fs::rename(&self.path, self.path.with_extension("bak"))?;
        }
        fs::rename(tmp, &self.path)
    }

    pub fn get(&self, name: &str) -> i64 {
        self.balances.get(name).copied().unwrap_or(0)
    }

    pub fn all(&self) -> Value {
        json!(self.balances)
    }

    fn once(&mut self, body: &Value, f: impl FnOnce(&mut Self) -> Value) -> io::Result<Value> {
        let nonce = body.get("nonce").and_then(Value::as_str).map(str::to_owned);
        if let Some(v) = nonce.as_ref().and_then(|n| self.seen.get(n)) {
            return Ok(v.clone());
        }
        let before = self.balances.clone();
        let reply = f(self);
        if let Err(e) = self.save() {
            self.balances = before;
            return Err(e);
        }
        if let Some(n) = nonce {
            self.seen.insert(n, reply.clone());
        }
        Ok(reply)
    }

    fn credit(&mut self, name: &str, amount: i64) {
        let b = self.balances.entry(name.to_owned()).or_insert(0);
        *b = b.saturating_add(amount.max(0)).min(MAX);
    }

    pub fn add(&mut self, name: &str, amount: i64, body: &Value) -> io::Result<Value> {
        self.once(body, |w| {
            w.credit(name, amount);
            json!(w.get(name))
        })
    }

    /// The game treats -1 as "not enough".
    pub fn spend(&mut self, name: &str, amount: i64, body: &Value) -> io::Result<Value> {
        self.once(body, |w| {
            let have = w.get(name);
            if amount < 0 || have < amount {
                return json!(-1);
            }
            w.balances.insert(name.to_owned(), have - amount);
            json!(have - amount)
        })
    }

    /// Swaps one currency for another, and gives the new balances. None if there is not enough.
    pub fn exchange(&mut self, body: &Value) -> Option<io::Result<Value>> {
        let text = |key: &str| body.get(key).and_then(Value::as_str);
        let (from, to) = (text("spend_currency")?.to_owned(), text("reward_currency")?.to_owned());
        let (cost, reward) = (as_amount(body.get("spend_amount")?)?, as_amount(body.get("reward_amount")?)?);
        if cost < 0 || self.get(&from) < cost {
            return None;
        }
        Some(self.once(body, |w| {
            *w.balances.entry(from.clone()).or_insert(0) -= cost;
            w.credit(&to, reward);
            json!({from.as_str(): w.get(&from), to.as_str(): w.get(&to)})
        }))
    }

    pub fn add_many(&mut self, body: &Value) -> io::Result<Value> {
        let rewards: Map<String, Value> =
            body.get("reward_list").and_then(Value::as_object).cloned().unwrap_or_default();
        self.once(body, |w| {
            for (name, v) in &rewards {
                if let Some(n) = as_amount(v) {
                    w.credit(name, n);
                }
            }
            w.all()
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn wallet(name: &str) -> Wallet {
        let p = std::env::temp_dir().join(format!("kkh-{}-{name}.json", std::process::id()));
        for old in [p.clone(), p.with_extension("bak"), p.with_extension("damaged")] {
            let _ = fs::remove_file(old);
        }
        Wallet::load(p).unwrap()
    }

    #[test]
    fn a_damaged_file_falls_back_to_the_last_good_one() {
        let mut w = wallet("damaged");
        w.add("diamonds", 5, &json!({})).unwrap();
        w.add("diamonds", 5, &json!({})).unwrap();
        fs::write(&w.path, "").unwrap();
        assert_eq!(Wallet::load(w.path.clone()).unwrap().get("diamonds"), 5);
        fs::write(&w.path, "{").unwrap();
        fs::write(w.path.with_extension("bak"), "{").unwrap();
        assert_eq!(Wallet::load(w.path.clone()).unwrap().get("diamonds"), 0);
        assert!(w.path.with_extension("damaged").exists());
    }

    #[test]
    fn retry_with_same_nonce_applies_once() {
        let mut w = wallet("retry");
        let b = json!({"nonce": "a"});
        assert_eq!(w.add("diamonds", 50, &b).unwrap(), json!(50));
        assert_eq!(w.add("diamonds", 50, &b).unwrap(), json!(50));
        assert_eq!(w.get("diamonds"), 50);
    }

    #[test]
    fn reward_names_carry_their_amount() {
        assert_eq!(reward_amount("50"), Some(50));
        assert_eq!(reward_amount("diamond_pack_150"), Some(150));
        assert_eq!(reward_amount("diamonds_reward_7"), Some(7));
        assert_eq!(reward_amount("mystery"), None);
    }

    #[test]
    fn cannot_overspend() {
        let mut w = wallet("spend");
        w.add("diamonds", 10, &json!({})).unwrap();
        assert_eq!(w.spend("diamonds", 11, &json!({})).unwrap(), json!(-1));
        assert_eq!(w.spend("diamonds", 4, &json!({})).unwrap(), json!(6));
    }

    #[test]
    fn exchange_needs_enough() {
        let mut w = wallet("exchange");
        w.add("dye", 10, &json!({})).unwrap();
        let body = json!({"spend_currency": "dye", "spend_amount": 6, "reward_currency": "diamonds", "reward_amount": "2"});
        assert_eq!(w.exchange(&body).unwrap().unwrap(), json!({"dye": 4, "diamonds": 2}));
        assert!(w.exchange(&body).is_none());
    }

    #[test]
    fn bulk_rewards_survive_reload() {
        let mut w = wallet("bulk");
        w.add_many(&json!({"nonce": "n", "reward_list": {"diamonds": 5, "dye": "7"}})).unwrap();
        let again = Wallet::load(w.path.clone()).unwrap();
        assert_eq!((again.get("diamonds"), again.get("dye")), (5, 7));
    }
}
