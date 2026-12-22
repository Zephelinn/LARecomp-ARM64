// APK assembly and signing: copies the kit's template APK (manifest, resources, dex, the runtime libraries; no game
// code), adds the libraries built on this PC, aligns stored entries (16 KiB for .so, 4 bytes otherwise), and signs
// with APK Signature Scheme v2 (ECDSA P-256, SHA-256) using a key generated on this PC the first time.

use ring::rand::SystemRandom;
use ring::signature::{EcdsaKeyPair, KeyPair, ECDSA_P256_SHA256_ASN1_SIGNING};
use sha2::{Digest, Sha256};
use std::fs;
use std::io::Read;
use std::path::Path;

pub struct NewEntry {
    pub name: String,
    pub data: Vec<u8>,
}

struct CdRecord {
    name: Vec<u8>,
    method: u16,
    crc: u32,
    csize: u32,
    usize: u32,
    offset: u32,
}

fn put16(v: &mut Vec<u8>, x: u16) {
    v.extend_from_slice(&x.to_le_bytes());
}
fn put32(v: &mut Vec<u8>, x: u32) {
    v.extend_from_slice(&x.to_le_bytes());
}

fn write_local(out: &mut Vec<u8>, cd: &mut Vec<CdRecord>, name: &str, method: u16, crc: u32, csize: u64, usize: u64,
               data: &[u8]) -> Result<(), String> {
    if csize > u32::MAX as u64 || usize > u32::MAX as u64 || out.len() as u64 > u32::MAX as u64 {
        return Err(format!("{name}: too large for a zip without zip64"));
    }
    let align: usize = if method == 0 { if name.ends_with(".so") { 16384 } else { 4 } } else { 0 };
    let offset = out.len();
    let mut extra_len = 0usize;
    if align != 0 {
        // zipalign's extra field 0xD935: alignment (u16) then zero padding
        let base = offset + 30 + name.len() + 6;
        extra_len = 6 + (align - base % align) % align;
    }
    put32(out, 0x0403_4b50);
    put16(out, 20);
    put16(out, 0x0800); // UTF-8 names, sizes in the header
    put16(out, method);
    put16(out, 0);
    put16(out, 0x0021); // 1980-01-01, as aapt2/zipalign write
    put32(out, crc);
    put32(out, csize as u32);
    put32(out, usize as u32);
    put16(out, name.len() as u16);
    put16(out, extra_len as u16);
    out.extend_from_slice(name.as_bytes());
    if extra_len != 0 {
        put16(out, 0xD935);
        put16(out, (extra_len - 4) as u16);
        put16(out, align as u16);
        out.resize(out.len() + extra_len - 6, 0);
    }
    out.extend_from_slice(data);
    cd.push(CdRecord { name: name.as_bytes().to_vec(), method, crc, csize: csize as u32, usize: usize as u32,
                       offset: offset as u32 });
    Ok(())
}

/// Builds the unsigned, aligned APK: template entries (raw copies) plus `extra` (stored).
pub fn assemble(template: &Path, extra: &[NewEntry]) -> Result<Vec<u8>, String> {
    let file = fs::File::open(template).map_err(|e| format!("{}: {e}", template.display()))?;
    let mut zip = zip::ZipArchive::new(file).map_err(|e| format!("template APK: {e}"))?;
    let mut out = Vec::with_capacity(256 << 20);
    let mut cd = Vec::new();
    let replaced: Vec<&str> = extra.iter().map(|e| e.name.as_str()).collect();
    for i in 0..zip.len() {
        let mut f = zip.by_index_raw(i).map_err(|e| e.to_string())?;
        let name = f.name().to_string();
        if name.starts_with("META-INF/") || replaced.contains(&name.as_str()) || name.ends_with('/') {
            continue;
        }
        let method = match f.compression() {
            zip::CompressionMethod::Stored => 0,
            zip::CompressionMethod::Deflated => 8,
            m => return Err(format!("template entry {name}: unsupported method {m:?}")),
        };
        let (crc, csize, usize) = (f.crc32(), f.compressed_size(), f.size());
        let mut data = Vec::with_capacity(csize as usize);
        f.read_to_end(&mut data).map_err(|e| e.to_string())?;
        write_local(&mut out, &mut cd, &name, method, crc, csize, usize, &data)?;
    }
    for e in extra {
        let crc = crc32fast::hash(&e.data);
        write_local(&mut out, &mut cd, &e.name, 0, crc, e.data.len() as u64, e.data.len() as u64, &e.data)?;
    }
    let cd_offset = out.len() as u32;
    for r in &cd {
        put32(&mut out, 0x0201_4b50);
        put16(&mut out, 20);
        put16(&mut out, 20);
        put16(&mut out, 0x0800);
        put16(&mut out, r.method);
        put16(&mut out, 0);
        put16(&mut out, 0x0021);
        put32(&mut out, r.crc);
        put32(&mut out, r.csize);
        put32(&mut out, r.usize);
        put16(&mut out, r.name.len() as u16);
        put16(&mut out, 0);
        put16(&mut out, 0);
        put16(&mut out, 0);
        put16(&mut out, 0);
        put32(&mut out, 0);
        put32(&mut out, r.offset);
        out.extend_from_slice(&r.name);
    }
    let cd_size = out.len() as u32 - cd_offset;
    put32(&mut out, 0x0605_4b50);
    put16(&mut out, 0);
    put16(&mut out, 0);
    put16(&mut out, cd.len() as u16);
    put16(&mut out, cd.len() as u16);
    put32(&mut out, cd_size);
    put32(&mut out, cd_offset);
    put16(&mut out, 0);
    Ok(out)
}

pub struct SigningKey {
    pkcs8: Vec<u8>,
    cert: Vec<u8>,
}

/// Loads the PC's APK signing key from `dir`, creating it (and its self-signed certificate) the first time.
pub fn load_or_create_key(dir: &Path) -> Result<(SigningKey, bool), String> {
    let kp = dir.join("apk-signing-key.pk8");
    let cp = dir.join("apk-signing-cert.der");
    if kp.exists() && cp.exists() {
        let pkcs8 = fs::read(&kp).map_err(|e| e.to_string())?;
        let cert = fs::read(&cp).map_err(|e| e.to_string())?;
        return Ok((SigningKey { pkcs8, cert }, false));
    }
    let rng = SystemRandom::new();
    let pkcs8 = EcdsaKeyPair::generate_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, &rng)
        .map_err(|_| "key generation failed")?
        .as_ref()
        .to_vec();
    let key_pair = rcgen::KeyPair::try_from(pkcs8.as_slice()).map_err(|e| e.to_string())?;
    let mut params = rcgen::CertificateParams::new(Vec::<String>::new()).map_err(|e| e.to_string())?;
    let mut dn = rcgen::DistinguishedName::new();
    dn.push(rcgen::DnType::CommonName, "LARecomp-ARM64 kit (generated on this PC)");
    params.distinguished_name = dn;
    let cert = params.self_signed(&key_pair).map_err(|e| e.to_string())?.der().to_vec();
    fs::create_dir_all(dir).map_err(|e| e.to_string())?;
    fs::write(&kp, &pkcs8).map_err(|e| e.to_string())?;
    fs::write(&cp, &cert).map_err(|e| e.to_string())?;
    Ok((SigningKey { pkcs8, cert }, true))
}

pub fn cert_sha256(key: &SigningKey) -> String {
    Sha256::digest(&key.cert).iter().map(|b| format!("{b:02x}")).collect()
}

fn find_eocd(apk: &[u8]) -> Result<usize, String> {
    if apk.len() < 22 {
        return Err("not a zip".into());
    }
    let lo = apk.len().saturating_sub(22 + 65535);
    (lo..=apk.len() - 22)
        .rev()
        .find(|&i| apk[i..i + 4] == [0x50, 0x4b, 0x05, 0x06])
        .ok_or_else(|| "no end of central directory".to_string())
}

fn chunked_digest(sections: &[&[u8]]) -> Vec<u8> {
    const CHUNK: usize = 1 << 20;
    let mut digests = Vec::new();
    let mut count = 0u32;
    for s in sections {
        for c in s.chunks(CHUNK) {
            let mut h = Sha256::new();
            h.update([0xa5u8]);
            h.update((c.len() as u32).to_le_bytes());
            h.update(c);
            digests.extend_from_slice(&h.finalize());
            count += 1;
        }
    }
    let mut h = Sha256::new();
    h.update([0x5au8]);
    h.update(count.to_le_bytes());
    h.update(&digests);
    h.finalize().to_vec()
}

fn lp(v: &mut Vec<u8>, data: &[u8]) {
    put32(v, data.len() as u32);
    v.extend_from_slice(data);
}

/// Inserts an APK Signing Block with one v2 signer before the central directory.
pub fn sign_v2(apk: &[u8], key: &SigningKey) -> Result<Vec<u8>, String> {
    const ALG_ECDSA_SHA256: u32 = 0x0201;
    let eocd_at = find_eocd(apk)?;
    let cd_off = u32::from_le_bytes(apk[eocd_at + 16..eocd_at + 20].try_into().unwrap()) as usize;
    let cd_size = u32::from_le_bytes(apk[eocd_at + 12..eocd_at + 16].try_into().unwrap()) as usize;
    if cd_off + cd_size != eocd_at {
        return Err("unexpected zip layout (data between central directory and its end record)".into());
    }
    let digest = chunked_digest(&[&apk[..cd_off], &apk[cd_off..eocd_at], &apk[eocd_at..]]);

    let rng = SystemRandom::new();
    let pair = EcdsaKeyPair::from_pkcs8(&ECDSA_P256_SHA256_ASN1_SIGNING, &key.pkcs8, &rng)
        .map_err(|e| format!("signing key: {e}"))?;
    let public_key = rcgen::KeyPair::try_from(key.pkcs8.as_slice()).map_err(|e| e.to_string())?.public_key_der();
    let _ = pair.public_key();

    let mut digest_rec = Vec::new();
    put32(&mut digest_rec, ALG_ECDSA_SHA256);
    lp(&mut digest_rec, &digest);
    let mut digests = Vec::new();
    lp(&mut digests, &digest_rec);
    let mut certs = Vec::new();
    lp(&mut certs, &key.cert);
    let mut signed_data = Vec::new();
    lp(&mut signed_data, &digests);
    lp(&mut signed_data, &certs);
    lp(&mut signed_data, &[]); // additional attributes

    let sig = pair.sign(&rng, &signed_data).map_err(|_| "signing failed")?;
    let mut sig_rec = Vec::new();
    put32(&mut sig_rec, ALG_ECDSA_SHA256);
    lp(&mut sig_rec, sig.as_ref());
    let mut sigs = Vec::new();
    lp(&mut sigs, &sig_rec);

    let mut signer = Vec::new();
    lp(&mut signer, &signed_data);
    lp(&mut signer, &sigs);
    lp(&mut signer, &public_key);
    let mut signers = Vec::new();
    lp(&mut signers, &signer);
    let mut value = Vec::new();
    lp(&mut value, &signers);

    let mut pairs = Vec::new();
    pairs.extend_from_slice(&((value.len() + 4) as u64).to_le_bytes());
    put32(&mut pairs, 0x7109_871a);
    pairs.extend_from_slice(&value);
    let block_size = (pairs.len() + 8 + 16) as u64;
    let mut block = Vec::new();
    block.extend_from_slice(&block_size.to_le_bytes());
    block.extend_from_slice(&pairs);
    block.extend_from_slice(&block_size.to_le_bytes());
    block.extend_from_slice(b"APK Sig Block 42");

    let mut out = Vec::with_capacity(apk.len() + block.len());
    out.extend_from_slice(&apk[..cd_off]);
    out.extend_from_slice(&block);
    out.extend_from_slice(&apk[cd_off..]);
    let new_cd = (cd_off + block.len()) as u32;
    let e = eocd_at + block.len();
    out[e + 16..e + 20].copy_from_slice(&new_cd.to_le_bytes());
    Ok(out)
}
