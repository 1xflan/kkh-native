//! Rust parts of the game host with a C interface: the local server's logic, and zlib streams.
#[allow(dead_code)]
mod server {
    include!(concat!(env!("OUT_DIR"), "/server.rs"));
}
use flate2::{Compress, Compression, Decompress, FlushCompress, FlushDecompress, Status};
use std::ffi::{c_char, c_int, CStr};

/// Starts the server on any free loopback port. Returns the port, or 0.
#[no_mangle]
pub unsafe extern "C" fn kkh_server_start(dir: *const c_char, log: c_int) -> c_int {
    let dir = CStr::from_ptr(dir).to_string_lossy().into_owned();
    server::start(dir.into(), log != 0).map_or(0, |p| p as c_int)
}

pub enum Z { In(Decompress), Out(Compress) }

#[no_mangle]
pub extern "C" fn kkh_z_new(deflate: c_int, level: c_int, zlib_header: c_int) -> *mut Z {
    let level = if (0..=9).contains(&level) { Compression::new(level as u32) } else { Compression::default() };
    Box::into_raw(Box::new(if deflate != 0 { Z::Out(Compress::new(level, zlib_header != 0)) } else { Z::In(Decompress::new(zlib_header != 0)) }))
}
#[no_mangle]
pub unsafe extern "C" fn kkh_z_free(z: *mut Z) { drop(Box::from_raw(z)) }

/// Moves on by as much as possible. in_len and out_len: room on entry, used on return.
/// Returns zlib's codes: 0 fine, 1 end of stream, -3 damaged data, -5 no progress.
#[no_mangle]
pub unsafe extern "C" fn kkh_z_run(z: *mut Z, inp: *const u8, in_len: *mut usize, out: *mut u8, out_len: *mut usize, flush: c_int) -> c_int {
    let empty = [0u8; 0];
    let i = if *in_len == 0 { &empty[..] } else { std::slice::from_raw_parts(inp, *in_len) };
    let mut none = [0u8; 0];
    let o = if *out_len == 0 { &mut none[..] } else { std::slice::from_raw_parts_mut(out, *out_len) };
    let (a, b, r) = match &mut *z {
        Z::In(d) => {
            let (a, b) = (d.total_in(), d.total_out());
            let r = d.decompress(i, o, if flush == 4 { FlushDecompress::Finish } else { FlushDecompress::None });
            (d.total_in() - a, d.total_out() - b, r.map_err(|_| ()))
        }
        Z::Out(d) => {
            let (a, b) = (d.total_in(), d.total_out());
            let f = match flush { 4 => FlushCompress::Finish, 0 => FlushCompress::None, 3 => FlushCompress::Full, _ => FlushCompress::Sync };
            let r = d.compress(i, o, f);
            (d.total_in() - a, d.total_out() - b, r.map_err(|_| ()))
        }
    };
    *in_len = a as usize;
    *out_len = b as usize;
    match r {
        Ok(Status::StreamEnd) => 1,
        Ok(Status::BufError) if a == 0 && b == 0 => -5,
        Ok(_) => 0,
        Err(()) => -3,
    }
}
