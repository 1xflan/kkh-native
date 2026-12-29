// The local server's source is shared with ../../server: read at build time, never edited here.
use std::{env, fs, path::Path};
fn main() {
    let dir = Path::new("../../server/src");
    let read = |f: &str| {
        println!("cargo:rerun-if-changed={}", dir.join(f).display());
        fs::read_to_string(dir.join(f)).unwrap().replace("//!", "//")
    };
    // One file: the wallet module inline, its command-line main unused, and a way to start inside this process.
    let main = read("main.rs").replacen("mod wallet;", &format!("mod wallet {{\n{}\n}}", read("wallet.rs")), 1);
    let start = r#"
pub fn start(dir: PathBuf, _log: bool) -> std::io::Result<u16> {
    std::fs::create_dir_all(&dir)?;
    let wallet = Arc::new(Mutex::new(Wallet::load(dir.join("wallet.json"))?));
    let listener = TcpListener::bind(("127.0.0.1", 0))?;
    let port = listener.local_addr()?.port();
    std::thread::spawn(move || {
        for stream in listener.incoming().flatten() {
            let wallet = Arc::clone(&wallet);
            std::thread::spawn(move || {
                if let Err(e) = serve(stream, &wallet) { eprintln!("connection: {e}"); }
            });
        }
    });
    Ok(port)
}
"#;
    fs::write(Path::new(&env::var("OUT_DIR").unwrap()).join("server.rs"), main + start).unwrap();
}
