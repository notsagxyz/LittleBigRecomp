//! psprecomp: recompilador estático de ejecutables de PSP (MIPS Allegrex) a C.
//! Se usa como programa en la PC (main.rs) y como biblioteca dentro de la app de Android, que traduce
//! en el teléfono el ejecutable del ISO del usuario (así el APK no lleva código del juego).
//! Genera: funcs_NNN.c, funcs.h, func_table.c, imports.c, image.bin, generated.cmake

mod analyze;
mod codegen;
mod elf;
mod vfpu;

use std::fmt::Write as _;
use std::fs;
use std::path::Path;

const INSNS_PER_FILE: usize = 30_000;

/// Traduce el ELF a C en `out_dir`. `overrides` es el texto de overrides.txt (una dirección por línea).
/// Devuelve los nombres de los archivos funcs_NNN.c generados.
pub fn run(elf_path: &Path, out_dir: &Path, overrides: &str, log: &mut dyn FnMut(&str)) -> Result<Vec<String>, String> {
    let data = fs::read(elf_path).map_err(|e| format!("no se pudo leer {}: {e}", elf_path.display()))?;
    let elf = elf::Elf::parse(&data).map_err(|e| format!("ELF inválido: {e}"))?;
    let out = out_dir;
    fs::create_dir_all(out).map_err(|e| format!("crear salida: {e}"))?;
    let wr = |name: &str, bytes: &[u8]| fs::write(out.join(name), bytes).map_err(|e| format!("escribir {name}: {e}"));

    log(&format!("ELF: entry=0x{:08X} base=0x{:08X} imagen={} B memoria={} B gp=0x{:08X} imports={}",
        elf.entry, elf.base, elf.image.len(), elf.mem_size, elf.gp, elf.imports.len()));

    let an = analyze::analyze(&elf);
    for (k, v) in &an.stats { log(&format!("  {k:<32} {v}")); }

    // Funciones reemplazadas por implementaciones nativas del runtime (ensamblador escrito a mano
    // que el análisis estático no puede seguir): una dirección por línea, `#` comenta.
    let overrides: std::collections::BTreeSet<u32> = overrides.lines()
        .filter_map(|l| { let t = l.split('#').next().unwrap().trim(); u32::from_str_radix(t.trim_start_matches("0x"), 16).ok() })
        .collect();
    log(&format!("  funciones reemplazadas            {}", overrides.len()));
    let mut g = codegen::Gen { elf: &elf, an: &an, stats: Default::default(), pfx: Default::default(), pfx_pending: false, overrides: overrides.clone() };

    // Prototipos
    let mut h = String::from("/* Generado por psprecomp. NO editar. */\n#pragma once\n#include \"psp_ctx.h\"\n#include \"psp_vfpu.h\"\n");
    for f in &an.funcs { let _ = writeln!(h, "void f_{:08X}(PspCtx* restrict c);", f.start); }
    for a in &overrides { let _ = writeln!(h, "void ovr_{a:08X}(PspCtx* restrict c); /* implementación nativa en el runtime */"); }
    for t in an.secondary.keys() { let _ = writeln!(h, "void f_{t:08X}(PspCtx* restrict c); /* entrada secundaria */"); }
    wr("funcs.h", h.as_bytes())?;

    // Cuerpos, partidos en archivos
    let mut file_idx = 0;
    let mut buf = String::new();
    let mut count = 0usize;
    let header = "/* Generado por psprecomp. NO editar. */\n#include \"funcs.h\"\n\n";
    let mut files = vec![];
    let by_start: std::collections::HashMap<u32, &analyze::Func> = an.funcs.iter().map(|f| (f.start, f)).collect();
    for f in &an.funcs {
        g.function(f, None, &mut buf);
        for (&t, &owner) in an.secondary.range(f.start..f.end) { if owner == f.start { g.function(by_start[&owner], Some(t), &mut buf); } }
        count += ((f.end - f.start) / 4) as usize;
        if count >= INSNS_PER_FILE {
            let name = format!("funcs_{file_idx:03}.c");
            wr(&name, format!("{header}{buf}").as_bytes())?;
            files.push(name);
            file_idx += 1;
            buf.clear();
            count = 0;
        }
    }
    if !buf.is_empty() {
        let name = format!("funcs_{file_idx:03}.c");
        wr(&name, format!("{header}{buf}").as_bytes())?;
        files.push(name);
    }

    // Tabla dirección -> función (ordenada, para búsqueda binaria en llamadas indirectas)
    let mut t = String::from("/* Generado por psprecomp. NO editar. */\n#include \"funcs.h\"\n#include \"psp_runtime_tables.h\"\nconst PspFuncEntry psp_func_table[] = {\n");
    for f in &an.funcs { let _ = writeln!(t, "  {{0x{:08X}u, f_{:08X}}},", f.start, f.start); }
    let _ = writeln!(t, "}};\nconst unsigned psp_func_count = {};", an.funcs.len());
    wr("func_table.c", t.as_bytes())?;

    // Imports
    let mut im = String::from("/* Generado por psprecomp. NO editar. */\n#include \"psp_runtime_tables.h\"\nconst PspImport psp_imports[] = {\n");
    for i in &elf.imports { let _ = writeln!(im, "  {{\"{}\", 0x{:08X}u, 0x{:08X}u}},", i.lib, i.nid, i.stub); }
    let _ = writeln!(im, "}};\nconst unsigned psp_import_count = {};", elf.imports.len());
    let _ = writeln!(im, "const uint32_t psp_entry = 0x{:08X}u;\nconst uint32_t psp_gp = 0x{:08X}u;\nconst uint32_t psp_image_base = 0x{:08X}u;\nconst uint32_t psp_image_size = {}u;\nconst uint32_t psp_mem_size = {}u;",
        elf.entry, elf.gp, elf.base, elf.image.len(), elf.mem_size);
    wr("imports.c", im.as_bytes())?;

    // Imagen inicial de memoria (código + datos) que el runtime copia a RAM de la PSP
    wr("image.bin", &elf.image)?;

    // Lista de fuentes para CMake (PC)
    let mut cm = String::from("set(PSP_GENERATED_SOURCES\n");
    for f in &files { let _ = writeln!(cm, "  ${{CMAKE_CURRENT_LIST_DIR}}/{f}"); }
    cm.push_str("  ${CMAKE_CURRENT_LIST_DIR}/func_table.c\n  ${CMAKE_CURRENT_LIST_DIR}/imports.c\n)\n");
    wr("generated.cmake", cm.as_bytes())?;

    log("Generación:");
    for (k, v) in &g.stats { log(&format!("  {k:<32} {v}")); }
    log(&format!("  archivos C                       {}", files.len()));
    Ok(files)
}

/// Entrada para la app (C): devuelve la cantidad de archivos funcs_NNN.c, o -1 si falla.
/// `log_fn` recibe cada línea de registro (puede ser nula).
#[no_mangle]
pub extern "C" fn psprecomp_run(elf_path: *const std::os::raw::c_char, out_dir: *const std::os::raw::c_char,
                                overrides: *const std::os::raw::c_char,
                                log_fn: Option<extern "C" fn(*const std::os::raw::c_char)>) -> i32 {
    use std::ffi::{CStr, CString};
    let s = |p: *const std::os::raw::c_char| if p.is_null() { String::new() } else { unsafe { CStr::from_ptr(p) }.to_string_lossy().into_owned() };
    let (elf, out, ovr) = (s(elf_path), s(out_dir), s(overrides));
    let mut log = |m: &str| if let Some(f) = log_fn { if let Ok(c) = CString::new(m) { f(c.as_ptr()) } };
    let r = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| run(Path::new(&elf), Path::new(&out), &ovr, &mut log)));
    match r {
        Ok(Ok(files)) => files.len() as i32,
        Ok(Err(e)) => { log(&format!("error: {e}")); -1 }
        Err(_) => { log("error: el recompilador falló"); -1 }
    }
}
