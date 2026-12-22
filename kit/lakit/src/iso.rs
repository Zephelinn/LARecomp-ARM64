// Xbox 360 game disc images (XDVDFS): find the game partition, walk the directory trees, extract the files.
// Same logic as LARecomp's install wizard (src/isoinstaller/larecomp_iso_installer.cpp) and xiso_extract.py.

use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::{Path, PathBuf};

const SECTOR: u64 = 2048;
const GAME_OFFSETS: [u64; 5] = [0x0000_0000, 0x0000_FB20, 0x0002_0600, 0x0208_0000, 0x0FD9_0000];
const MAGIC: &[u8] = b"MICROSOFT*XBOX*MEDIA";

pub struct Entry {
    pub path: String,
    pub offset: u64,
    pub length: u64,
}

fn read_at(f: &mut File, offset: u64, n: usize) -> Result<Vec<u8>, String> {
    let mut buf = vec![0u8; n];
    f.seek(SeekFrom::Start(offset)).map_err(|e| e.to_string())?;
    f.read_exact(&mut buf).map_err(|e| format!("short read at {offset:#x}: {e}"))?;
    Ok(buf)
}

fn le16(b: &[u8], at: usize) -> u16 {
    u16::from_le_bytes([b[at], b[at + 1]])
}
fn le32(b: &[u8], at: usize) -> u32 {
    u32::from_le_bytes([b[at], b[at + 1], b[at + 2], b[at + 3]])
}

pub fn list(iso: &Path) -> Result<Vec<Entry>, String> {
    let mut f = File::open(iso).map_err(|e| format!("{}: {e}", iso.display()))?;
    let size = f.metadata().map_err(|e| e.to_string())?.len();
    let mut game = None;
    for c in GAME_OFFSETS {
        let at = c + 32 * SECTOR;
        if at + MAGIC.len() as u64 <= size && read_at(&mut f, at, MAGIC.len())? == MAGIC {
            game = Some(c);
            break;
        }
    }
    let game = game.ok_or("not an Xbox 360 game disc image (no XDVDFS volume found)")?;
    let vol = read_at(&mut f, game + 32 * SECTOR + 20, 8)?;
    let (root_sector, root_size) = (le32(&vol, 0) as u64, le32(&vol, 4));
    if !(13..=(32 << 20)).contains(&root_size) {
        return Err("invalid root directory in the disc image".into());
    }
    let mut entries = Vec::new();
    let mut pending: Vec<(u64, u64, String)> = vec![(game + root_sector * SECTOR, 0, String::new())];
    let mut guard = 0usize;
    while let Some((dir, node, prefix)) = pending.pop() {
        guard += 1;
        if guard > 1_000_000 {
            return Err("directory tree too large or cyclic".into());
        }
        let h = read_at(&mut f, dir + node, 14)?;
        let (left, right) = (le16(&h, 0), le16(&h, 2));
        let (sector, length, attributes, name_len) = (le32(&h, 4) as u64, le32(&h, 8) as u64, h[12], h[13]);
        if left == 0xFFFF {
            continue; // padding at the end of a directory sector
        }
        if name_len == 0 || name_len > 240 {
            return Err(format!("invalid directory entry at {:#x}", dir + node));
        }
        let name: String = read_at(&mut f, dir + node + 14, name_len as usize)?.iter().map(|&c| c as char).collect();
        if left != 0 {
            pending.push((dir, left as u64 * 4, prefix.clone()));
        }
        if right != 0 {
            pending.push((dir, right as u64 * 4, prefix.clone()));
        }
        if attributes & 0x10 != 0 {
            if length != 0 {
                pending.push((game + sector * SECTOR, 0, format!("{prefix}{name}/")));
            }
        } else {
            entries.push(Entry { path: format!("{prefix}{name}"), offset: game + sector * SECTOR, length });
        }
    }
    entries.sort_by(|a, b| a.path.cmp(&b.path));
    Ok(entries)
}

/// Reads the title ID from an XEX2 header (optional header 0x00040006, execution info).
pub fn xex_title_id(header: &[u8]) -> Option<u32> {
    if header.len() < 0x18 || &header[..4] != b"XEX2" {
        return None;
    }
    let be = |at: usize| -> Option<u32> {
        header.get(at..at + 4).map(|b| u32::from_be_bytes([b[0], b[1], b[2], b[3]]))
    };
    let count = be(0x14)? as usize;
    for i in 0..count.min(256) {
        let key = be(0x18 + i * 8)?;
        let value = be(0x1C + i * 8)? as usize;
        if key == 0x0004_0006 {
            return be(value + 0xC);
        }
    }
    None
}

pub fn extract(iso: &Path, out: &Path, mut progress: impl FnMut(f64, &str)) -> Result<(), String> {
    let entries = list(iso)?;
    let mut f = File::open(iso).map_err(|e| e.to_string())?;
    let xex = entries.iter().find(|e| e.path.eq_ignore_ascii_case("default.xex")).ok_or("the disc image has no default.xex")?;
    let header = read_at(&mut f, xex.offset, xex.length.min(16384) as usize)?;
    crate::check_title(xex_title_id(&header))?;
    let total: u64 = entries.iter().map(|e| e.length).sum::<u64>().max(1);
    let mut done = 0u64;
    let mut buf = vec![0u8; 8 << 20];
    for e in &entries {
        let parts: Vec<&str> = e.path.split('/').collect();
        if parts.iter().any(|p| p.is_empty() || *p == "." || *p == ".." || p.contains(['\\', ':'])) {
            return Err(format!("unsafe path in the disc image: {:?}", e.path));
        }
        let mut target = PathBuf::from(out);
        for p in &parts {
            target.push(p);
        }
        if let Some(parent) = target.parent() {
            fs::create_dir_all(parent).map_err(|e| e.to_string())?;
        }
        if fs::metadata(&target).map(|m| m.len() == e.length).unwrap_or(false) {
            done += e.length; // already there from an earlier run
            continue;
        }
        let tmp = target.with_extension("part");
        let mut w = File::create(&tmp).map_err(|err| format!("{}: {err}", tmp.display()))?;
        f.seek(SeekFrom::Start(e.offset)).map_err(|e| e.to_string())?;
        let mut left = e.length;
        while left > 0 {
            let n = left.min(buf.len() as u64) as usize;
            f.read_exact(&mut buf[..n]).map_err(|err| format!("the disc image ends inside {}: {err}", e.path))?;
            w.write_all(&buf[..n]).map_err(|e| e.to_string())?;
            left -= n as u64;
            done += n as u64;
            progress(done as f64 / total as f64, &e.path);
        }
        drop(w);
        fs::rename(&tmp, &target).map_err(|e| e.to_string())?;
    }
    Ok(())
}
