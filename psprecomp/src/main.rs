//! psprecomp: recompilador estático de ejecutables de PSP (MIPS Allegrex) a C.
//! Uso: psprecomp <EBOOT.elf> <dir_salida>
//! Genera: funcs_NNN.c, funcs.h, func_table.c, imports.c, image.bin, image.h

mod analyze;
mod codegen;
mod elf;
mod vfpu;

use std::fmt::Write as _;
use std::fs;
use std::path::Path;

const INSNS_PER_FILE: usize = 30_000;

fn main() {
    let args: Vec<String> = std::env::args().collect();
    if args.len() < 3 {
        eprintln!("uso: psprecomp <EBOOT.elf> <dir_salida>");
        std::process::exit(2);
    }
    let data = fs::read(&args[1]).unwrap_or_else(|e| { eprintln!("no se pudo leer {}: {e}", args[1]); std::process::exit(1) });
    let elf = elf::Elf::parse(&data).unwrap_or_else(|e| { eprintln!("ELF inválido: {e}"); std::process::exit(1) });
    let out = Path::new(&args[2]);
    fs::create_dir_all(out).expect("crear salida");

    println!("ELF: entry=0x{:08X} base=0x{:08X} imagen={} B memoria={} B gp=0x{:08X} imports={}",
        elf.entry, elf.base, elf.image.len(), elf.mem_size, elf.gp, elf.imports.len());

    let an = analyze::analyze(&elf);
    for (k, v) in &an.stats { println!("  {k:<32} {v}"); }

    // Funciones reemplazadas por implementaciones nativas del runtime (ensamblador escrito a mano
    // que el análisis estático no puede seguir). Archivo: overrides.txt junto al ejecutable o
    // en el directorio actual; una dirección por línea, `#` comenta.
    let ovr_path = std::env::var("PSPRECOMP_OVERRIDES").unwrap_or_else(|_| "psprecomp/overrides.txt".into());
    let overrides: std::collections::BTreeSet<u32> = fs::read_to_string(&ovr_path).unwrap_or_default().lines()
        .filter_map(|l| { let t = l.split('#').next().unwrap().trim(); u32::from_str_radix(t.trim_start_matches("0x"), 16).ok() })
        .collect();
    println!("  funciones reemplazadas            {} ({ovr_path})", overrides.len());
    let mut g = codegen::Gen { elf: &elf, an: &an, stats: Default::default(), pfx: Default::default(), pfx_pending: false, overrides: overrides.clone() };

    // Prototipos
    let mut h = String::from("/* Generado por psprecomp. NO editar. */\n#pragma once\n#include \"psp_ctx.h\"\n#include \"psp_vfpu.h\"\n");
    for f in &an.funcs { let _ = writeln!(h, "void f_{:08X}(PspCtx* restrict c);", f.start); }
    for a in &overrides { let _ = writeln!(h, "void ovr_{a:08X}(PspCtx* restrict c); /* implementación nativa en el runtime */"); }
    for t in an.secondary.keys() { let _ = writeln!(h, "void f_{t:08X}(PspCtx* restrict c); /* entrada secundaria */"); }
    fs::write(out.join("funcs.h"), h).unwrap();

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
            fs::write(out.join(&name), format!("{header}{buf}")).unwrap();
            files.push(name);
            file_idx += 1;
            buf.clear();
            count = 0;
        }
    }
    if !buf.is_empty() {
        let name = format!("funcs_{file_idx:03}.c");
        fs::write(out.join(&name), format!("{header}{buf}")).unwrap();
        files.push(name);
    }

    // Tabla dirección -> función (ordenada, para búsqueda binaria en llamadas indirectas)
    let mut t = String::from("/* Generado por psprecomp. NO editar. */\n#include \"funcs.h\"\n#include \"psp_runtime_tables.h\"\nconst PspFuncEntry psp_func_table[] = {\n");
    for f in &an.funcs { let _ = writeln!(t, "  {{0x{:08X}u, f_{:08X}}},", f.start, f.start); }
    let _ = writeln!(t, "}};\nconst unsigned psp_func_count = {};", an.funcs.len());
    fs::write(out.join("func_table.c"), t).unwrap();

    // Imports
    let mut im = String::from("/* Generado por psprecomp. NO editar. */\n#include \"psp_runtime_tables.h\"\nconst PspImport psp_imports[] = {\n");
    for i in &elf.imports { let _ = writeln!(im, "  {{\"{}\", 0x{:08X}u, 0x{:08X}u}},", i.lib, i.nid, i.stub); }
    let _ = writeln!(im, "}};\nconst unsigned psp_import_count = {};", elf.imports.len());
    let _ = writeln!(im, "const uint32_t psp_entry = 0x{:08X}u;\nconst uint32_t psp_gp = 0x{:08X}u;\nconst uint32_t psp_image_base = 0x{:08X}u;\nconst uint32_t psp_image_size = {}u;\nconst uint32_t psp_mem_size = {}u;",
        elf.entry, elf.gp, elf.base, elf.image.len(), elf.mem_size);
    fs::write(out.join("imports.c"), im).unwrap();

    // Imagen inicial de memoria (código + datos) que el runtime copia a RAM de la PSP
    fs::write(out.join("image.bin"), &elf.image).unwrap();

    // Lista de fuentes para CMake
    let mut cm = String::from("set(PSP_GENERATED_SOURCES\n");
    for f in &files { let _ = writeln!(cm, "  ${{CMAKE_CURRENT_LIST_DIR}}/{f}"); }
    cm.push_str("  ${CMAKE_CURRENT_LIST_DIR}/func_table.c\n  ${CMAKE_CURRENT_LIST_DIR}/imports.c\n)\n");
    fs::write(out.join("generated.cmake"), cm).unwrap();

    println!("Generación:");
    for (k, v) in &g.stats { println!("  {k:<32} {v}"); }
    println!("  archivos C                       {}", files.len());
}
