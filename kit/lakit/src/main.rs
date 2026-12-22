// lakit: the LARecomp-ARM64 build kit. It turns the player's own Midnight Club: Los Angeles (Xbox 360) into a PC
// build or an Android APK on the player's machine. The kit holds no game code or game data: the game's executable is
// recompiled here (ReXGlue codegen), compiled with the bundled Clang (PC) or the Android NDK (downloaded from
// Google), and linked with the kit's prebuilt, game-independent libraries (ReXGlue SDK runtime, LARecomp's own code,
// the Plume renderer). The shader pack is built from the player's archives.
//
// Progress lines for RecompLauncher: `progress <0..1> <text>` on stdout.

mod apk;
mod iso;

use std::collections::VecDeque;
use std::env;
use std::fs;
use std::io::{self, BufRead, Read, Write};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::{Arc, Mutex};
use std::time::Instant;

use sha2::{Digest, Sha256};

const VERSION: &str = env!("CARGO_PKG_VERSION");
const MCLA_TITLE_ID: u32 = 0x545407F8;
const REQUIRED: [&str; 4] = ["default.xex", "xarchive_audio.rpf", "xarchive_audlo.rpf", "xarchive_cache.rpf"];
const NDK_URL: &str = if cfg!(windows) {
    "https://dl.google.com/android/repository/android-ndk-r30-windows.zip"
} else {
    "https://dl.google.com/android/repository/android-ndk-r30-linux.zip"
};
// sha256 of the NDK r30 packages as downloaded from dl.google.com (checked after download)
const NDK_SHA256: &str = if cfg!(windows) {
    "b830098aaf18b67a42eb831c404e15e5f2990a474f054ac145b0bc957ac6d729"
} else {
    "NDK_LINUX_SHA256"
};
const NDK_HOST: &str = if cfg!(windows) { "windows-x86_64" } else { "linux-x86_64" };
const EXE: &str = if cfg!(windows) { ".exe" } else { "" };
// Microsoft's C runtime and Windows SDK, fetched by xwin: the versions the kit's PC libraries were built with
const MSVC_CRT_VERSION: &str = "14.44.17.14";
const WINSDK_VERSION: &str = "10.0.26100";

pub fn check_title(id: Option<u32>) -> Result<(), String> {
    match id {
        Some(MCLA_TITLE_ID) => Ok(()),
        Some(other) => Err(format!(
            "default.xex is not Midnight Club: Los Angeles Complete Edition (title ID {other:08X}, expected {MCLA_TITLE_ID:08X})"
        )),
        None => Err("default.xex has no title ID (not an XEX2 executable?)".into()),
    }
}

fn progress(f: f64, text: &str) {
    println!("progress {:.3} {}", f.clamp(0.0, 1.0), text);
    let _ = io::stdout().flush();
}

fn die(msg: impl AsRef<str>) -> ! {
    eprintln!("lakit: error: {}", msg.as_ref());
    if env::var_os("LAKIT_PAUSE").is_some() {
        pause();
    }
    std::process::exit(1)
}

fn pause() {
    eprint!("Press Enter to close.");
    let _ = io::stdin().read_line(&mut String::new());
}

fn sha256_file(p: &Path) -> Result<String, String> {
    let mut f = fs::File::open(p).map_err(|e| format!("{}: {e}", p.display()))?;
    let mut h = Sha256::new();
    let mut buf = vec![0u8; 1 << 20];
    loop {
        let n = f.read(&mut buf).map_err(|e| e.to_string())?;
        if n == 0 {
            break;
        }
        h.update(&buf[..n]);
    }
    Ok(h.finalize().iter().map(|b| format!("{b:02x}")).collect())
}

fn slash(p: &Path) -> String {
    p.to_string_lossy().replace('\\', "/")
}

struct Opts {
    game: Option<PathBuf>,
    data: PathBuf,
    jobs: usize,
    msvc: String,
    accept_ms: bool,
    accept_android: bool,
    ndk: Option<PathBuf>,
    ndk_zip: Option<PathBuf>,
    install: bool,
    link_game: bool,
    no_pack: bool,
    keep_work: bool,
    rest: Vec<String>,
}

struct Kit {
    root: PathBuf,
}

impl Kit {
    fn p(&self, rel: &str) -> PathBuf {
        self.root.join(rel)
    }
    fn tool(&self, name: &str) -> PathBuf {
        self.root.join("tools").join(format!("{name}{EXE}"))
    }
}

fn run_logged(cmd: &mut Command, log: &Path, what: &str) -> Result<(), String> {
    if let Some(d) = log.parent() {
        let _ = fs::create_dir_all(d);
    }
    let out = fs::File::create(log).map_err(|e| format!("{}: {e}", log.display()))?;
    let err = out.try_clone().map_err(|e| e.to_string())?;
    let status = cmd
        .stdin(Stdio::null())
        .stdout(out)
        .stderr(err)
        .status()
        .map_err(|e| format!("{what}: cannot start {:?}: {e}", cmd.get_program()))?;
    if !status.success() {
        let text = fs::read_to_string(log).unwrap_or_default();
        let tail: Vec<&str> = text.lines().rev().take(25).collect();
        let tail: Vec<&str> = tail.into_iter().rev().collect();
        return Err(format!("{what} failed ({status}); log: {}\n{}", log.display(), tail.join("\n")));
    }
    Ok(())
}

/// Runs compile jobs `jobs` at a time; each job is (description, command, log file).
fn run_parallel(jobs: Vec<(String, Command, PathBuf)>, threads: usize, base: f64, span: f64, label: &str)
    -> Result<(), String> {
    let total = jobs.len().max(1);
    let queue = Arc::new(Mutex::new(jobs.into_iter().collect::<VecDeque<_>>()));
    let done = Arc::new(Mutex::new(0usize));
    let failed: Arc<Mutex<Option<String>>> = Arc::new(Mutex::new(None));
    let mut handles = Vec::new();
    for _ in 0..threads.max(1) {
        let (q, d, f) = (queue.clone(), done.clone(), failed.clone());
        let label = label.to_string();
        handles.push(std::thread::spawn(move || loop {
            if f.lock().unwrap().is_some() {
                return;
            }
            let job = q.lock().unwrap().pop_front();
            let Some((desc, mut cmd, log)) = job else { return };
            if let Err(e) = run_logged(&mut cmd, &log, &desc) {
                *f.lock().unwrap() = Some(e);
                return;
            }
            let _ = fs::remove_file(&log);
            let mut n = d.lock().unwrap();
            *n += 1;
            progress(base + span * (*n as f64 / total as f64), &format!("{label} {}/{total}", *n));
        }));
    }
    for h in handles {
        let _ = h.join();
    }
    let r = failed.lock().unwrap().take();
    match r {
        Some(e) => Err(e),
        None => Ok(()),
    }
}

// ---------------------------------------------------------------------------------------------------------------
// game files

fn check_game_dir(dir: &Path) -> Result<(), String> {
    let missing: Vec<&str> = REQUIRED.iter().copied().filter(|f| !dir.join(f).is_file()).collect();
    if !missing.is_empty() {
        return Err(format!("{} lacks {}: point the kit at your MCLA disc image (.iso) or at the folder holding \
                            default.xex and the xarchive_*.rpf files", dir.display(), missing.join(", ")));
    }
    let mut head = vec![0u8; 16384];
    let mut f = fs::File::open(dir.join("default.xex")).map_err(|e| e.to_string())?;
    let n = f.read(&mut head).map_err(|e| e.to_string())?;
    check_title(iso::xex_title_id(&head[..n]))
}

/// Returns the folder holding the game files: the given folder, or the disc image extracted into data/MCLA_Game_Files.
fn prepare_game(o: &Opts, base: f64, span: f64) -> Result<PathBuf, String> {
    // RecompLauncher reopens the copy picker when it reads `wrong-input <id> <reason>`
    let wrong = |e: String| {
        if env::var_os("RECOMPLAUNCHER").is_some() {
            println!("wrong-input game {}", e.replace('\n', " "));
        }
        e
    };
    let Some(game) = o.game.clone() else {
        // run again without the copy (RecompLauncher keeps_copy): use the files kept next to the last build
        let kept = o.data.join("LARecomp/MCLA_Game_Files");
        if check_game_dir(&kept).is_ok() {
            return Ok(kept);
        }
        return Err(wrong("no game given: use --game <MCLA .iso or game folder>".into()));
    };
    if game.is_dir() {
        check_game_dir(&game).map_err(wrong)?;
        return Ok(game);
    }
    if !game.is_file() {
        return Err(wrong(format!("{} does not exist", game.display())));
    }
    let out = o.data.join("MCLA_Game_Files");
    progress(base, "extracting the disc image");
    let mut last = Instant::now();
    iso::extract(&game, &out, |f, name| {
        if last.elapsed().as_millis() > 500 {
            last = Instant::now();
            progress(base + span * f, &format!("extracting {name}"));
        }
    }).map_err(wrong)?;
    check_game_dir(&out).map_err(wrong)?;
    Ok(out)
}

// ---------------------------------------------------------------------------------------------------------------
// codegen and the shader pack (shared by the PC and Android builds)

struct Project {
    dir: PathBuf,       // data/work/project: manifest, config, generated/
    xex_image: PathBuf, // the decompressed executable image (for the shader pack)
}

fn codegen(kit: &Kit, o: &Opts, game: &Path) -> Result<Project, String> {
    let work = o.data.join("work");
    let dir = work.join("project");
    fs::create_dir_all(&dir).map_err(|e| e.to_string())?;
    let xex = game.join("default.xex");
    let xex_image = work.join("xex_image.bin");
    let stamp_path = dir.join("lakit-codegen.stamp");
    let stamp = format!("{VERSION} {}", sha256_file(&xex)?);
    if fs::read_to_string(&stamp_path).ok().as_deref() == Some(stamp.as_str()) && xex_image.is_file() {
        progress(0.12, "recompiled code is up to date");
        return Ok(Project { dir, xex_image });
    }
    fs::copy(kit.p("src/LARecomp/larecomp_config.toml"), dir.join("larecomp_config.toml"))
        .map_err(|e| format!("kit file larecomp_config.toml: {e}"))?;
    let manifest = fs::read_to_string(kit.p("src/LARecomp/larecomp_manifest.toml")).map_err(|e| e.to_string())?;
    let manifest: String = manifest
        .lines()
        .map(|l| {
            if l.trim_start().starts_with("file_path") {
                format!("file_path = \"{}\"", slash(&xex))
            } else {
                l.to_string()
            }
        })
        .collect::<Vec<_>>()
        .join("\n");
    fs::write(dir.join("larecomp_manifest.toml"), manifest + "\n").map_err(|e| e.to_string())?;
    let _ = fs::remove_dir_all(dir.join("generated"));
    progress(0.08, "recompiling default.xex (ReXGlue codegen)");
    let mut cmd = Command::new(kit.tool("rexglue"));
    cmd.current_dir(&dir)
        .arg("codegen")
        .arg("larecomp_manifest.toml")
        .arg(format!("--dump_xex_image={}", slash(&xex_image)));
    run_logged(&mut cmd, &work.join("logs/codegen.log"), "codegen")?;
    if !dir.join("generated/larecomp_init.cpp").is_file() || !xex_image.is_file() {
        return Err("codegen finished without output (see logs/codegen.log)".into());
    }
    fs::write(&stamp_path, stamp).map_err(|e| e.to_string())?;
    progress(0.12, "codegen done");
    Ok(Project { dir, xex_image })
}

fn shader_pack(kit: &Kit, o: &Opts, game: &Path, proj: &Project) -> Result<PathBuf, String> {
    let work = o.data.join("work");
    let pack = work.join("mcla_shaders.v8.pack");
    let stamp_path = work.join("lakit-pack.stamp");
    let cache = game.join("xarchive_cache.rpf");
    let stamp = format!("{VERSION} {} {}", fs::metadata(&cache).map(|m| m.len()).unwrap_or(0),
                        sha256_file(&proj.xex_image)?);
    if pack.is_file() && fs::read_to_string(&stamp_path).ok().as_deref() == Some(stamp.as_str()) {
        progress(0.16, "shader pack is up to date");
        return Ok(pack);
    }
    let bundles = work.join("shader-bundles");
    let hlsl = work.join("shader-hlsl");
    let _ = fs::remove_dir_all(&bundles);
    let _ = fs::remove_dir_all(&hlsl);
    progress(0.13, "reading shader containers from xarchive_cache.rpf");
    let mut cmd = Command::new(kit.tool("rpf_dump"));
    cmd.arg(&cache).arg(&bundles);
    run_logged(&mut cmd, &work.join("logs/rpf_dump.log"), "rpf_dump")?;
    fs::copy(&proj.xex_image, bundles.join("zz_xex_image.bin")).map_err(|e| e.to_string())?;
    progress(0.14, "translating shaders (XenosRecomp, DXC to SPIR-V)");
    let mut cmd = Command::new(kit.tool("XenosRecomp"));
    cmd.current_dir(kit.p("tools"))
        .arg(&bundles)
        .arg(&hlsl)
        .arg(kit.p("tools/shader_common.h"))
        .arg("--hlsl")
        .arg("--pack")
        .arg(&pack);
    if !cfg!(windows) {
        cmd.env("LD_LIBRARY_PATH", kit.p("tools"));
    }
    run_logged(&mut cmd, &work.join("logs/xenosrecomp.log"), "XenosRecomp")?;
    let _ = fs::remove_dir_all(&bundles);
    let _ = fs::remove_dir_all(&hlsl);
    if !pack.is_file() {
        return Err("XenosRecomp wrote no pack (see logs/xenosrecomp.log)".into());
    }
    fs::write(&stamp_path, stamp).map_err(|e| e.to_string())?;
    progress(0.16, "shader pack built");
    Ok(pack)
}

fn generated_sources(proj: &Project) -> Result<Vec<PathBuf>, String> {
    let mut v: Vec<PathBuf> = fs::read_dir(proj.dir.join("generated"))
        .map_err(|e| e.to_string())?
        .filter_map(|e| e.ok().map(|e| e.path()))
        .filter(|p| p.extension().map(|x| x == "cpp").unwrap_or(false))
        .collect();
    v.sort();
    Ok(v)
}

fn pch_header(proj: &Project, dir: &Path) -> Result<PathBuf, String> {
    fs::create_dir_all(dir).map_err(|e| e.to_string())?;
    let h = dir.join("lakit_pch.hxx");
    fs::write(&h, format!("#pragma clang system_header\n#include \"{}\"\n",
                          slash(&proj.dir.join("generated/larecomp_pch.h")))).map_err(|e| e.to_string())?;
    Ok(h)
}

// ---------------------------------------------------------------------------------------------------------------
// Microsoft C runtime / Windows SDK (PC build on Windows)

enum Msvc {
    System { vctools: PathBuf, winsdk: PathBuf },
    Sysroot(PathBuf),
}

/// An installed Visual Studio / Build Tools with the C++ workload, and the Windows SDK: (VC tools dir, SDK dir).
fn system_msvc() -> Option<(PathBuf, PathBuf)> {
    if !cfg!(windows) {
        return None;
    }
    let pf = env::var("ProgramFiles(x86)").unwrap_or_else(|_| "C:\\Program Files (x86)".into());
    let vswhere = Path::new(&pf).join("Microsoft Visual Studio/Installer/vswhere.exe");
    let out = Command::new(vswhere)
        .args(["-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
               "-property", "installationPath"])
        .output()
        .ok()?;
    let path = String::from_utf8_lossy(&out.stdout).trim().to_string();
    if path.is_empty() {
        return None;
    }
    let vctools = newest_subdir(&Path::new(&path).join("VC/Tools/MSVC")).ok()?;
    let winsdk = Path::new(&pf).join("Windows Kits/10");
    (vctools.join("lib/x64").is_dir() && winsdk.join("Lib").is_dir()).then_some((vctools, winsdk))
}

fn ask(question: &str) -> bool {
    eprint!("{question} [y/N] ");
    let _ = io::stderr().flush();
    let mut line = String::new();
    if io::stdin().lock().read_line(&mut line).is_err() {
        return false;
    }
    matches!(line.trim(), "y" | "Y" | "yes" | "YES" | "Yes")
}

fn msvc_setup(kit: &Kit, o: &Opts) -> Result<Msvc, String> {
    let sysroot = o.data.join("msvc");
    let have_sysroot = sysroot.join("VC/Tools/MSVC").is_dir();
    let system = || system_msvc().map(|(vctools, winsdk)| Msvc::System { vctools, winsdk });
    match o.msvc.as_str() {
        "system" => return system().ok_or_else(|| "no Visual Studio / Build Tools with the C++ workload found".into()),
        "auto" if have_sysroot => return Ok(Msvc::Sysroot(sysroot)),
        "auto" if system().is_some() => {
            progress(0.17, "using the installed Visual Studio / Build Tools C++ libraries");
            return Ok(system().unwrap());
        }
        "auto" | "download" => {}
        other => return Err(format!("--msvc {other}: use auto, system or download")),
    }
    if have_sysroot {
        return Ok(Msvc::Sysroot(sysroot));
    }
    eprintln!("The PC build needs Microsoft's C++ runtime libraries and the Windows SDK. They are not in the kit.");
    eprintln!("lakit can download them from Microsoft (about 400 MB, x64 only) with xwin. By continuing you accept");
    eprintln!("Microsoft's license terms: https://go.microsoft.com/fwlink/?LinkId=2086102");
    eprintln!("(Alternative: install \"Visual Studio Build Tools\" with the C++ workload and run lakit again.)");
    if !o.accept_ms && !ask("Download them and accept Microsoft's license?") {
        return Err("Microsoft's C++ libraries are needed (pass --accept-microsoft-license or install the Build Tools)"
            .into());
    }
    progress(0.17, "downloading Microsoft's C runtime and Windows SDK (xwin)");
    let cache = o.data.join("work/xwin-cache");
    let mut cmd = Command::new(kit.tool("xwin"));
    cmd.args(["--accept-license", "--arch", "x86_64", "--http-retry", "3", "--crt-version", MSVC_CRT_VERSION,
              "--sdk-version", WINSDK_VERSION, "--cache-dir"])
        .arg(&cache)
        .args(["splat", "--use-winsysroot-style", "--preserve-ms-arch-notation", "--disable-symlinks", "--output"])
        .arg(&sysroot);
    run_logged(&mut cmd, &o.data.join("work/logs/xwin.log"), "xwin")?;
    let _ = fs::remove_dir_all(&cache);
    Ok(Msvc::Sysroot(sysroot))
}

fn newest_subdir(p: &Path) -> Result<PathBuf, String> {
    let mut v: Vec<PathBuf> = fs::read_dir(p)
        .map_err(|e| format!("{}: {e}", p.display()))?
        .filter_map(|e| e.ok().map(|e| e.path()))
        .filter(|p| p.is_dir())
        .collect();
    v.sort();
    v.pop().ok_or_else(|| format!("{} is empty", p.display()))
}

fn msvc_compile_flags(m: &Msvc) -> Result<Vec<String>, String> {
    let Msvc::Sysroot(root) = m else { return Ok(vec![]) };
    let vc = newest_subdir(&root.join("VC/Tools/MSVC"))?;
    let sdk_inc = newest_subdir(&root.join("Windows Kits/10/Include"))?;
    let mut v = vec!["-nostdlibinc".to_string()];
    for d in [vc.join("include"), sdk_inc.join("ucrt"), sdk_inc.join("shared"), sdk_inc.join("um"),
              sdk_inc.join("winrt")] {
        // after clang's own headers (its intrinsics must win over MSVC's), like clang-cl's -imsvc
        v.push("-idirafter".into());
        v.push(slash(&d));
    }
    Ok(v)
}

// ---------------------------------------------------------------------------------------------------------------
// PC build (Windows)

fn pc_common_flags(kit: &Kit, proj: &Project) -> Vec<String> {
    let src = kit.p("src/LARecomp");
    let inc = kit.p("pc/include");
    let mut v: Vec<String> = ["--driver-mode=g++", "--target=x86_64-pc-windows-msvc", "-DNOMINMAX",
        "-DREX_HAS_D3D12=1", "-DREX_HAS_VULKAN=1", "-DSPDLOG_COMPILED_LIB", "-DSPDLOG_FMT_EXTERNAL",
        "-DWIN32_LEAN_AND_MEAN"].iter().map(|s| s.to_string()).collect();
    for i in [&proj.dir, &src, &src.join("src"), &proj.dir.join("generated")] {
        v.push(format!("-I{}", slash(i)));
    }
    for i in [&inc, &inc.join("dxc")] {
        v.push("-isystem".into());
        v.push(slash(i));
    }
    v.extend(["-march=x86-64-v2", "-O3", "-DNDEBUG", "-std=gnu++23", "-D_DLL", "-D_MT", "-Xclang",
              "--dependent-lib=msvcrt", "-msse4.1", "-w"].iter().map(|s| s.to_string()));
    v
}

fn build_pc(kit: &Kit, o: &Opts) -> Result<(), String> {
    if !cfg!(windows) {
        return Err("the PC build of this kit is for Windows; on Linux use `lakit apk`".into());
    }
    let game = prepare_game(o, 0.0, 0.05)?;
    let out_dir = o.data.join("LARecomp");
    let build_stamp = out_dir.join("lakit-build.stamp");
    let stamp = format!("{VERSION} {} pack={}", sha256_file(&game.join("default.xex"))?, !o.no_pack);
    if fs::read_to_string(&build_stamp).ok().as_deref() == Some(stamp.as_str()) && out_dir.join("larecomp.exe").is_file()
        && check_game_dir(&out_dir.join("MCLA_Game_Files")).is_ok() {
        progress(1.0, "Already built");
        return Ok(());
    }
    let proj = codegen(kit, o, &game)?;
    let pack = if o.no_pack { None } else { Some(shader_pack(kit, o, &game, &proj)?) };
    let msvc = msvc_setup(kit, o)?;
    let clang = kit.p("llvm/bin/clang.exe");
    let obj = o.data.join("work/obj-pc");
    fs::create_dir_all(&obj).map_err(|e| e.to_string())?;
    let mut common = msvc_compile_flags(&msvc)?;
    common.extend(pc_common_flags(kit, &proj));
    let logs = o.data.join("work/logs");

    // precompiled header for the generated code
    progress(0.2, "compiling the precompiled header");
    let pch_hdr = pch_header(&proj, &obj)?;
    let pch = obj.join("lakit_pch.hxx.pch");
    let recomp_flags = ["-fasync-exceptions", "-gline-tables-only"];
    let mut cmd = Command::new(&clang);
    cmd.args(&common).args(recomp_flags).args(["-Xclang", "-emit-pch", "-x", "c++-header", "-c"]).arg(&pch_hdr)
        .arg("-o").arg(&pch);
    run_logged(&mut cmd, &logs.join("pch-pc.log"), "precompiled header")?;

    let mut jobs = Vec::new();
    let mut objs = Vec::new();
    for s in generated_sources(&proj)? {
        let name = s.file_name().unwrap().to_string_lossy().to_string();
        let o_path = obj.join(format!("{name}.obj"));
        let mut cmd = Command::new(&clang);
        cmd.args(&common).args(recomp_flags)
            .args(["-Xclang", "-include-pch", "-Xclang"]).arg(&pch)
            .args(["-Xclang", "-include", "-Xclang"]).arg(&pch_hdr)
            .arg("-c").arg(&s).arg("-o").arg(&o_path);
        jobs.push((format!("compile {name}"), cmd, logs.join(format!("cc-{name}.log"))));
        objs.push(o_path);
    }
    let main_obj = obj.join("main.cpp.obj");
    let mut cmd = Command::new(&clang);
    cmd.args(&common)
        .args(["-DLARECOMP_HAS_GPU=1", "-DREXGLUE_BUILD_CONFIG=\"Release\"", "-D_CRT_SECURE_NO_WARNINGS", "-c"])
        .arg(kit.p("src/LARecomp/src/main.cpp")).arg("-o").arg(&main_obj);
    jobs.push(("compile main.cpp".into(), cmd, logs.join("cc-main.log")));
    objs.push(main_obj);
    run_parallel(jobs, o.jobs, 0.22, 0.6, "compiling")?;

    progress(0.84, "linking larecomp.exe");
    fs::create_dir_all(&out_dir).map_err(|e| e.to_string())?;
    let lib = kit.p("pc/lib");
    let exe_tmp = obj.join("larecomp.exe");
    let mut cmd = Command::new(kit.p("llvm/bin/lld-link.exe"));
    cmd.args(["/nologo", "/machine:x64", "/subsystem:windows", "/manifest:embed", "/debug:none"])
        .arg(format!("/out:{}", exe_tmp.display()));
    match &msvc {
        Msvc::Sysroot(root) => {
            cmd.arg(format!("/winsysroot:{}", root.display()));
        }
        Msvc::System { vctools, winsdk } => {
            cmd.arg(format!("/vctoolsdir:{}", vctools.display())).arg(format!("/winsdkdir:{}", winsdk.display()));
        }
    }
    cmd.arg("/lldignoreenv");
    cmd.args(&objs);
    cmd.arg(format!("/wholearchive:{}", lib.join("larecomp_app.lib").display()));
    for l in ["larecomp_app.lib", "larecomp.rc.res", "keycaps.rc.res", "plume.lib", "o1heap.lib", "rexruntime.lib",
              "spdlog.lib", "fmt.lib", "SDL3-static.lib"] {
        cmd.arg(lib.join(l));
    }
    cmd.args(["dxgi.lib", "d3d12.lib", "psapi.lib", "winhttp.lib", "mfplat.lib", "mfreadwrite.lib", "mfuuid.lib",
              "ole32.lib", "ws2_32.lib", "kernel32.lib", "user32.lib", "gdi32.lib", "winmm.lib", "imm32.lib",
              "oleaut32.lib", "version.lib", "uuid.lib", "advapi32.lib", "setupapi.lib", "shell32.lib", "hid.lib",
              "dinput8.lib", "dxguid.lib", "winspool.lib", "comdlg32.lib", "oldnames.lib", "msvcrt.lib"]);
    run_logged(&mut cmd, &logs.join("link-pc.log"), "link")?;

    progress(0.9, "copying the runtime files");
    copy_tree(&kit.p("pc/runtime"), &out_dir)?;
    fs::copy(&exe_tmp, out_dir.join("larecomp.exe")).map_err(|e| e.to_string())?;
    if let Some(pack) = pack {
        fs::create_dir_all(out_dir.join("assets")).map_err(|e| e.to_string())?;
        fs::copy(&pack, out_dir.join("assets/mcla_shaders.v8.pack")).map_err(|e| e.to_string())?;
    }
    place_game(&game, &out_dir.join("MCLA_Game_Files"), o.link_game, 0.92, 0.07)?;
    if !o.keep_work {
        let _ = fs::remove_dir_all(&obj);
    }
    fs::write(&build_stamp, &stamp).map_err(|e| e.to_string())?;
    progress(1.0, &format!("done: {}", out_dir.join("larecomp.exe").display()));
    println!("PC build ready: {}", out_dir.join("larecomp.exe").display());
    Ok(())
}

fn copy_tree(from: &Path, to: &Path) -> Result<(), String> {
    for e in fs::read_dir(from).map_err(|e| format!("{}: {e}", from.display()))? {
        let e = e.map_err(|e| e.to_string())?;
        let t = to.join(e.file_name());
        if e.path().is_dir() {
            fs::create_dir_all(&t).map_err(|e| e.to_string())?;
            copy_tree(&e.path(), &t)?;
        } else {
            fs::copy(e.path(), &t).map_err(|err| format!("{}: {err}", t.display()))?;
        }
    }
    Ok(())
}

/// Makes the game files available next to the build: hard links when possible (same drive, no extra space),
/// otherwise a copy. Skipped when the game already is that folder (extracted from a disc image there).
fn place_game(game: &Path, target: &Path, link_only: bool, base: f64, span: f64) -> Result<(), String> {
    let same = fs::canonicalize(game).ok() == fs::canonicalize(target).ok();
    if same {
        return Ok(());
    }
    fs::create_dir_all(target).map_err(|e| e.to_string())?;
    let mut names: Vec<PathBuf> = fs::read_dir(game)
        .map_err(|e| e.to_string())?
        .filter_map(|e| e.ok().map(|e| e.path()))
        .filter(|p| p.is_file())
        .collect();
    names.sort();
    let n = names.len().max(1);
    for (i, p) in names.iter().enumerate() {
        let t = target.join(p.file_name().unwrap());
        if fs::metadata(&t).map(|m| m.len()).ok() == fs::metadata(p).map(|m| m.len()).ok() {
            continue;
        }
        let _ = fs::remove_file(&t);
        if fs::hard_link(p, &t).is_err() {
            if link_only {
                return Err(format!("cannot link {} (different drive?)", p.display()));
            }
            progress(base + span * i as f64 / n as f64, &format!("copying {}", p.display()));
            fs::copy(p, &t).map_err(|e| format!("{}: {e}", t.display()))?;
        }
    }
    Ok(())
}

// ---------------------------------------------------------------------------------------------------------------
// Android NDK

fn download(url: &str, to: &Path, base: f64, span: f64, label: &str) -> Result<(), String> {
    let resp = ureq::get(url).call().map_err(|e| format!("{url}: {e}"))?;
    let total: u64 = resp.header("Content-Length").and_then(|v| v.parse().ok()).unwrap_or(0);
    let tmp = to.with_extension("part");
    let mut f = fs::File::create(&tmp).map_err(|e| e.to_string())?;
    let mut r = resp.into_reader();
    let mut buf = vec![0u8; 1 << 20];
    let (mut got, mut last) = (0u64, Instant::now());
    loop {
        let n = r.read(&mut buf).map_err(|e| format!("{url}: {e}"))?;
        if n == 0 {
            break;
        }
        f.write_all(&buf[..n]).map_err(|e| e.to_string())?;
        got += n as u64;
        if last.elapsed().as_millis() > 1000 {
            last = Instant::now();
            let frac = if total > 0 { got as f64 / total as f64 } else { 0.0 };
            progress(base + span * frac, &format!("{label}: {} / {} MB", got >> 20, total >> 20));
        }
    }
    drop(f);
    if total > 0 && got != total {
        return Err(format!("{url}: download ended at {got} of {total} bytes"));
    }
    fs::rename(&tmp, to).map_err(|e| e.to_string())?;
    Ok(())
}

fn ndk_setup(o: &Opts) -> Result<PathBuf, String> {
    if let Some(d) = &o.ndk {
        return Ok(d.clone());
    }
    let ndk = o.data.join("ndk/android-ndk-r30");
    let tc = ndk.join("toolchains/llvm/prebuilt").join(NDK_HOST);
    if tc.join(format!("bin/clang++{EXE}")).is_file() || tc.join("bin/clang++.cmd").is_file() {
        return Ok(ndk);
    }
    let zip_path = match &o.ndk_zip {
        Some(z) => z.clone(),
        None => {
            eprintln!("The Android build needs the Android NDK r30 (compiler and system libraries). It is not in the");
            eprintln!("kit. lakit downloads it from Google ({NDK_URL}, about 700 MB) and unpacks the parts it");
            eprintln!("needs. By continuing you accept the Android Software Development Kit License Agreement:");
            eprintln!("https://developer.android.com/studio/terms");
            if !o.accept_android && !ask("Download the NDK and accept Google's license?") {
                return Err("the Android NDK is needed (pass --accept-android-sdk-license, or --ndk <folder>)".into());
            }
            let z = o.data.join("ndk/android-ndk-r30.zip");
            fs::create_dir_all(z.parent().unwrap()).map_err(|e| e.to_string())?;
            if !z.is_file() {
                download(NDK_URL, &z, 0.17, 0.08, "downloading the Android NDK")?;
            }
            z
        }
    };
    progress(0.25, "checking the NDK download");
    let sum = sha256_file(&zip_path)?;
    if !NDK_SHA256.starts_with("NDK_") && sum != NDK_SHA256 {
        return Err(format!("{}: sha256 {sum} is not the NDK r30 package ({NDK_SHA256})", zip_path.display()));
    }
    progress(0.26, "unpacking the NDK");
    let f = fs::File::open(&zip_path).map_err(|e| e.to_string())?;
    let mut z = zip::ZipArchive::new(f).map_err(|e| e.to_string())?;
    let pre = format!("android-ndk-r30/toolchains/llvm/prebuilt/{NDK_HOST}/");
    let keep = |name: &str| -> bool {
        if name == "android-ndk-r30/source.properties" || name == "android-ndk-r30/NOTICE" {
            return true;
        }
        let Some(rest) = name.strip_prefix(&pre) else { return false };
        rest.starts_with("bin/") || rest.starts_with("lib/clang/") || rest.starts_with("lib64/")
            || (rest.starts_with("lib/") && !rest.contains('/') ) || rest.starts_with("sysroot/usr/include/")
            || rest.starts_with("sysroot/usr/lib/aarch64-linux-android/") || rest == "NOTICE"
            || (rest.starts_with("lib/") && (rest.ends_with(".dll") || rest.ends_with(".so") || rest.contains(".so.")))
    };
    let base = o.data.join("ndk");
    let n = z.len();
    for i in 0..n {
        let mut e = z.by_index(i).map_err(|e| e.to_string())?;
        let name = e.name().to_string();
        if !keep(&name) || name.ends_with('/') {
            continue;
        }
        let Some(rel) = e.enclosed_name() else { continue };
        let t = base.join(rel);
        if let Some(p) = t.parent() {
            fs::create_dir_all(p).map_err(|e| e.to_string())?;
        }
        let mut w = fs::File::create(&t).map_err(|err| format!("{}: {err}", t.display()))?;
        io::copy(&mut e, &mut w).map_err(|e| e.to_string())?;
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            if let Some(mode) = e.unix_mode() {
                let _ = fs::set_permissions(&t, fs::Permissions::from_mode(mode));
            }
        }
        if i % 500 == 0 {
            progress(0.26 + 0.04 * i as f64 / n as f64, "unpacking the NDK");
        }
    }
    if o.ndk_zip.is_none() {
        let _ = fs::remove_file(&zip_path);
    }
    Ok(ndk)
}

// ---------------------------------------------------------------------------------------------------------------
// Android build

fn build_apk(kit: &Kit, o: &Opts) -> Result<(), String> {
    let game = prepare_game(o, 0.0, 0.05)?;
    let proj = codegen(kit, o, &game)?;
    let pack = shader_pack(kit, o, &game, &proj)?;
    let ndk = ndk_setup(o)?;
    let tc = ndk.join("toolchains/llvm/prebuilt").join(NDK_HOST);
    let sysroot = tc.join("sysroot");
    let clang = tc.join(format!("bin/clang{EXE}"));
    let obj = o.data.join("work/obj-android");
    fs::create_dir_all(&obj).map_err(|e| e.to_string())?;
    let logs = o.data.join("work/logs");
    let src = kit.p("src/LARecomp");
    let inc = kit.p("android/include");
    let mut common: Vec<String> = vec!["--driver-mode=g++".into(), "--target=aarch64-none-linux-android30".into(),
                                       format!("--sysroot={}", slash(&sysroot)), "-DREX_HAS_VULKAN=1".into(),
                                       "-DSPDLOG_COMPILED_LIB".into(), "-DSPDLOG_FMT_EXTERNAL".into()];
    for i in [&proj.dir, &src, &src.join("src"), &proj.dir.join("generated")] {
        common.push(format!("-I{}", slash(i)));
    }
    common.extend(["-isystem".to_string(), slash(&inc)]);
    common.extend(["-DANDROID", "-fdata-sections", "-ffunction-sections", "-funwind-tables",
        "-fstack-protector-strong", "-no-canonical-prefixes", "-D_FORTIFY_SOURCE=2", "-O3", "-DNDEBUG",
        "-march=armv8.2-a", "-std=gnu++23", "-fPIC", "-pthread", "-w"].iter().map(|s| s.to_string()));

    progress(0.31, "compiling the precompiled header (arm64)");
    let pch_hdr = pch_header(&proj, &obj)?;
    let pch = obj.join("lakit_pch.hxx.pch");
    let mut cmd = Command::new(&clang);
    cmd.args(&common).args(["-gline-tables-only", "-Xclang", "-emit-pch", "-x", "c++-header", "-c"]).arg(&pch_hdr)
        .arg("-o").arg(&pch);
    run_logged(&mut cmd, &logs.join("pch-android.log"), "precompiled header")?;
    let mut jobs = Vec::new();
    let mut objs = Vec::new();
    for s in generated_sources(&proj)? {
        let name = s.file_name().unwrap().to_string_lossy().to_string();
        let o_path = obj.join(format!("{name}.o"));
        let mut cmd = Command::new(&clang);
        cmd.args(&common).arg("-gline-tables-only")
            .args(["-Xclang", "-include-pch", "-Xclang"]).arg(&pch)
            .args(["-Xclang", "-include", "-Xclang"]).arg(&pch_hdr)
            .arg("-c").arg(&s).arg("-o").arg(&o_path);
        jobs.push((format!("compile {name}"), cmd, logs.join(format!("cc-a-{name}.log"))));
        objs.push(o_path);
    }
    let main_obj = obj.join("main.cpp.o");
    let mut cmd = Command::new(&clang);
    cmd.args(&common)
        .args(["-DLARECOMP_HAS_GPU=1", "-DREXGLUE_BUILD_CONFIG=\"Release\"", "-Dlarecomp_EXPORTS"])
        .arg(format!("-I{}", slash(&src.join("android/compat"))))
        .arg("-c").arg(src.join("src/main.cpp")).arg("-o").arg(&main_obj);
    jobs.push(("compile main.cpp".into(), cmd, logs.join("cc-a-main.log")));
    objs.push(main_obj);
    run_parallel(jobs, o.jobs, 0.33, 0.5, "compiling (arm64)")?;

    progress(0.85, "linking libmain.so");
    let lib = kit.p("android/lib");
    let so = obj.join("libmain.so");
    let mut cmd = Command::new(&clang);
    cmd.args(["--driver-mode=g++", "--target=aarch64-none-linux-android30"])
        .arg(format!("--sysroot={}", slash(&sysroot)))
        .args(["-fPIC", "-O3", "-Wl,--build-id=sha1", "-Wl,--no-undefined-version", "-Wl,--no-undefined",
               "-Qunused-arguments", "-Wl,--gc-sections", "-Wl,-u,JNI_OnLoad", "-shared", "-Wl,-soname,libmain.so",
               "-o"]).arg(&so)
        .args(&objs)
        .arg("-Wl,--whole-archive").arg(lib.join("liblarecomp_app.a")).arg("-Wl,--no-whole-archive");
    for l in ["libplume.a", "librexruntime.so", "libspdlog.a", "libfmt.a"] {
        cmd.arg(lib.join(l));
    }
    cmd.arg("-pthread").arg(lib.join("libSDL3.a"))
        .args(["-lm", "-lOpenSLES", "-llog"])
        .arg(lib.join("libadrenotools.a")).arg(lib.join("liblinkernsbypass.a"))
        .args(["-landroid", "-ldl", "-latomic", "-lm"]);
    run_logged(&mut cmd, &logs.join("link-android.log"), "link")?;
    let stripped = obj.join("libmain.stripped.so");
    let mut cmd = Command::new(tc.join(format!("bin/llvm-strip{EXE}")));
    cmd.arg("--strip-unneeded").arg("-o").arg(&stripped).arg(&so);
    run_logged(&mut cmd, &logs.join("strip.log"), "strip")?;

    progress(0.9, "packaging and signing the APK");
    let libcxx = sysroot.join("usr/lib/aarch64-linux-android/libc++_shared.so");
    let extra = vec![
        apk::NewEntry { name: "lib/arm64-v8a/libmain.so".into(),
                        data: fs::read(&stripped).map_err(|e| e.to_string())? },
        apk::NewEntry { name: "lib/arm64-v8a/libc++_shared.so".into(),
                        data: fs::read(&libcxx).map_err(|e| format!("{}: {e}", libcxx.display()))? },
    ];
    let unsigned = apk::assemble(&kit.p("android/template.apk"), &extra)?;
    let (key, created) = apk::load_or_create_key(&o.data.join("signing"))?;
    if created {
        eprintln!("Created this PC's APK signing key in {} (keep it: updates must be signed with the same key).",
                  o.data.join("signing").display());
    }
    let signed = apk::sign_v2(&unsigned, &key)?;
    let out_dir = o.data.join("android");
    fs::create_dir_all(out_dir.join("android-files/assets")).map_err(|e| e.to_string())?;
    let apk_path = out_dir.join(format!("LARecomp-ARM64-{VERSION}.apk"));
    fs::write(&apk_path, signed).map_err(|e| e.to_string())?;
    fs::copy(&pack, out_dir.join("android-files/assets/mcla_shaders.v8.pack")).map_err(|e| e.to_string())?;
    fs::write(out_dir.join("android-files/larecomp.toml.native-renderer"),
              "# Copy as larecomp.toml into Android/data/org.larecomp.android/files/ to start with the native renderer\n\
               # (Plume, about 60 fps while driving on an Adreno 830). Needs assets/mcla_shaders.v8.pack next to it.\n\
               mcla_gpu = true\nmcla_native_gfx_nocp = true\n").map_err(|e| e.to_string())?;
    if !o.keep_work {
        let _ = fs::remove_dir_all(&obj);
    }
    println!("APK ready: {}", apk_path.display());
    println!("signing certificate sha256: {}", apk::cert_sha256(&key));
    println!("Game files for the phone: copy your game folder ({}) to", game.display());
    println!("  Android/data/org.larecomp.android/files/game/   (default.xex and the xarchive_*.rpf files)");
    println!("and {} to", out_dir.join("android-files/assets").display());
    println!("  Android/data/org.larecomp.android/files/assets/");
    if o.install {
        adb_install(&apk_path, &game, &out_dir)?;
    }
    progress(1.0, &format!("done: {}", apk_path.display()));
    Ok(())
}

fn adb_install(apk_path: &Path, game: &Path, out_dir: &Path) -> Result<(), String> {
    let adb = env::var("ADB").unwrap_or_else(|_| "adb".into());
    let dest = "/sdcard/Android/data/org.larecomp.android/files";
    let run = |args: &[&str]| -> Result<(), String> {
        let st = Command::new(&adb).args(args).status().map_err(|e| format!("adb: {e} (install platform-tools \
                                                                            or set ADB)"))?;
        if st.success() { Ok(()) } else { Err(format!("adb {} failed", args.join(" "))) }
    };
    progress(0.95, "installing the APK with adb");
    run(&["install", "-r", &apk_path.to_string_lossy()])?;
    run(&["shell", "mkdir", "-p", &format!("{dest}/game"), &format!("{dest}/assets")])?;
    run(&["push", &out_dir.join("android-files/assets/mcla_shaders.v8.pack").to_string_lossy(),
          &format!("{dest}/assets/")])?;
    for f in fs::read_dir(game).map_err(|e| e.to_string())? {
        let p = f.map_err(|e| e.to_string())?.path();
        if p.is_file() {
            run(&["push", &p.to_string_lossy(), &format!("{dest}/game/")])?;
        }
    }
    // Android 16: files adb creates are not readable by the app until their modes are opened up
    run(&["shell", "chmod", "-R", "a+rwX", dest])?;
    Ok(())
}

fn play(o: &Opts) -> Result<(), String> {
    let dir = o.data.join("LARecomp");
    let exe = dir.join("larecomp.exe");
    if !exe.is_file() {
        return Err(format!("{} not found: build it first (lakit pc --game ...)", exe.display()));
    }
    let mut cmd = Command::new(&exe);
    cmd.current_dir(&dir);
    if env::var_os("RECOMPLAUNCHER").is_some() && !o.rest.iter().any(|a| a.starts_with("--user_data_root")) {
        // RecompLauncher lets a game write only under its install and data folders
        cmd.arg(format!("--user_data_root={}", o.data.join("user").display()));
    }
    let st = cmd.args(&o.rest).status().map_err(|e| e.to_string())?;
    if !st.success() {
        return Err(format!("the game exited with {st}"));
    }
    Ok(())
}

// ---------------------------------------------------------------------------------------------------------------

const HELP: &str = "lakit - LARecomp-ARM64 build kit (Midnight Club: Los Angeles CE, from your own copy)

usage:
  lakit                                     interactive: asks for your game and what to build
  lakit pc  --game <MCLA.iso | game folder> build larecomp.exe (Windows)
  lakit apk --game <MCLA.iso | game folder> build a signed APK for Android (arm64)
  lakit extract <MCLA.iso> <folder>         extract the disc image only
  lakit play [-- game options]              start the PC build
  lakit version

options:
  --data <folder>                  where everything goes (default: the kit folder's `data`)
  --jobs <n>                       parallel compiles (default: all cores)
  --msvc auto|system|download      PC: Microsoft C++ libraries from Visual Studio/Build Tools or a download
  --accept-microsoft-license       PC: agree to Microsoft's terms for that download without asking
  --accept-android-sdk-license     Android: agree to Google's terms for the NDK download without asking
  --ndk <folder>                   Android: an unpacked NDK r30 to use instead of downloading
  --ndk-zip <file>                 Android: a downloaded android-ndk-r30 zip to unpack (checked by sha256)
  --install                        Android: install the APK and copy the game with adb
  --no-shader-pack                 PC: skip the shader pack (only the native renderer needs it)
  --keep-work                      keep object files

The kit holds no game code or data. Your default.xex is recompiled on this computer.";

fn parse(args: &[String], kit: &Kit) -> Result<(String, Opts), String> {
    let default_data = env::var_os("LAKIT_DATA")
        .or_else(|| env::var_os("RECOMPLAUNCHER_DATA"))
        .map(PathBuf::from)
        .unwrap_or_else(|| kit.p("data"));
    let mut o = Opts { game: None, data: default_data, jobs: std::thread::available_parallelism().map(|n| n.get())
        .unwrap_or(4), msvc: "auto".into(), accept_ms: false, accept_android: false, ndk: None, ndk_zip: None,
        install: false, link_game: false, no_pack: false, keep_work: false, rest: vec![] };
    let mut cmd = String::new();
    let mut pos = Vec::new();
    let mut i = 0;
    while i < args.len() {
        // --name=value is the same as --name value
        let (a, inline) = match args[i].split_once('=') {
            Some((k, v)) if args[i].starts_with("--") => (k, Some(v.to_string())),
            _ => (args[i].as_str(), None),
        };
        let mut val = || -> Result<String, String> {
            if let Some(v) = inline.clone() {
                return Ok(v);
            }
            i += 1;
            args.get(i).cloned().ok_or_else(|| format!("{a} needs a value"))
        };
        match a {
            "--game" => o.game = Some(PathBuf::from(val()?)),
            "--data" => o.data = PathBuf::from(val()?),
            "--jobs" => o.jobs = val()?.parse().map_err(|_| "--jobs: not a number")?,
            "--msvc" => o.msvc = val()?,
            "--ndk" => o.ndk = Some(PathBuf::from(val()?)),
            "--ndk-zip" => o.ndk_zip = Some(PathBuf::from(val()?)),
            "--accept-microsoft-license" => o.accept_ms = true,
            "--accept-android-sdk-license" => o.accept_android = true,
            "--install" => o.install = true,
            "--link-game" => o.link_game = true,
            "--no-shader-pack" => o.no_pack = true,
            "--keep-work" => o.keep_work = true,
            "--" => {
                o.rest = args[i + 1..].to_vec();
                break;
            }
            s if s.starts_with("--") => return Err(format!("unknown option {s}")),
            s if cmd.is_empty() => cmd = s.to_string(),
            s => pos.push(s.to_string()),
        }
        i += 1;
    }
    if cmd == "extract" {
        if pos.len() != 2 {
            return Err("usage: lakit extract <MCLA.iso> <folder>".into());
        }
        o.game = Some(PathBuf::from(&pos[0]));
        o.rest = vec![pos[1].clone()];
    } else if !pos.is_empty() {
        return Err(format!("unexpected argument {}", pos[0]));
    }
    Ok((cmd, o))
}

fn interactive(kit: &Kit, mut o: Opts) -> Result<(), String> {
    eprintln!("LARecomp-ARM64 kit {VERSION}: builds Midnight Club: Los Angeles CE from your own copy.");
    eprintln!("Drag your MCLA disc image (.iso) or the folder with default.xex onto this window, then press Enter:");
    let mut line = String::new();
    io::stdin().lock().read_line(&mut line).map_err(|e| e.to_string())?;
    let game = line.trim().trim_matches('"').to_string();
    if game.is_empty() {
        return Err("no game given".into());
    }
    o.game = Some(PathBuf::from(game));
    eprintln!("Build for: 1) this PC   2) Android (APK)   3) both");
    line.clear();
    io::stdin().lock().read_line(&mut line).map_err(|e| e.to_string())?;
    match line.trim() {
        "1" => build_pc(kit, &o),
        "2" => build_apk(kit, &o),
        "3" => build_pc(kit, &o).and_then(|_| build_apk(kit, &o)),
        _ => Err("pick 1, 2 or 3".into()),
    }
}

fn main() {
    let args: Vec<String> = env::args().skip(1).collect();
    let root = env::var_os("LAKIT_ROOT").map(PathBuf::from).unwrap_or_else(|| {
        env::current_exe().ok().and_then(|p| p.parent().map(Path::to_path_buf)).unwrap_or_else(|| ".".into())
    });
    let kit = Kit { root };
    let (cmd, o) = match parse(&args, &kit) {
        Ok(v) => v,
        Err(e) => die(e),
    };
    let r = match cmd.as_str() {
        "" => {
            env::set_var("LAKIT_PAUSE", "1");
            let r = interactive(&kit, o);
            if r.is_ok() {
                pause();
            }
            r
        }
        "pc" | "prepare" => build_pc(&kit, &o),
        "apk" => build_apk(&kit, &o),
        "extract" => {
            let out = PathBuf::from(&o.rest[0]);
            iso::extract(o.game.as_ref().unwrap(), &out, |f, n| progress(f, n))
                .and_then(|_| check_game_dir(&out))
                .map(|_| println!("extracted to {}", out.display()))
        }
        "play" => play(&o),
        "version" => {
            println!("lakit {VERSION}");
            Ok(())
        }
        "help" | "-h" => {
            println!("{HELP}");
            Ok(())
        }
        other => Err(format!("unknown command {other} (lakit help)")),
    };
    if let Err(e) = r {
        die(e);
    }
}
