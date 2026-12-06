//! Descubrimiento de funciones y tablas de saltos.
//!
//! Semillas "fuertes": entry, .init/.fini, destinos de `jal`, FDEs de .eh_frame, .ctors/.dtors.
//! Semillas "débiles": punteros a código en .rodata/.data y pares lui+addiu en el código
//! (vtables, callbacks, entradas de hilos). Una semilla débil se descarta si una rama de la
//! función anterior cae más allá de ella (era una etiqueta interna, no una función).

use crate::elf::Elf;
use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};

pub struct Func {
    pub start: u32,
    pub end: u32,
}

pub struct Analysis {
    pub code_start: u32,
    pub code_end: u32,
    pub funcs: Vec<Func>,
    pub starts: BTreeSet<u32>,
    /// entrada secundaria -> inicio de la función que la contiene
    pub secondary: BTreeMap<u32, u32>,
    /// pc del `jr` -> destinos de su tabla de saltos
    pub jump_tables: HashMap<u32, Vec<u32>>,
    pub stats: BTreeMap<&'static str, usize>,
}

pub fn simm(x: u32) -> i32 { (x & 0xFFFF) as u16 as i16 as i32 }

/// Destino de una rama o salto directo, si la instrucción lo es.
pub fn branch_target(pc: u32, x: u32) -> Option<u32> {
    let op = x >> 26;
    let rs = (x >> 21) & 31;
    let rt = (x >> 16) & 31;
    let rel = pc.wrapping_add(4).wrapping_add((simm(x) << 2) as u32);
    match op {
        2 | 3 => Some((pc.wrapping_add(4) & 0xF000_0000) | ((x & 0x03FF_FFFF) << 2)),
        4..=7 | 0x14..=0x17 => Some(rel),
        1 if matches!(rt, 0..=3 | 0x10..=0x13) => Some(rel),
        0x11 | 0x12 if rs == 8 => Some(rel),
        _ => None,
    }
}

fn read_uleb(d: &[u8], p: &mut usize) -> u64 {
    let (mut r, mut s) = (0u64, 0);
    loop { let b = d[*p]; *p += 1; r |= ((b & 0x7F) as u64) << s; s += 7; if b & 0x80 == 0 { return r; } }
}

/// Inicios de función según los FDE de .eh_frame.
fn eh_frame_starts(elf: &Elf) -> Vec<u32> {
    let Some(sec) = elf.section(".eh_frame") else { return vec![] };
    let base = sec.addr;
    let d: Vec<u8> = (0..sec.size).map(|i| elf.r8(base + i)).collect();
    let mut cie_enc: HashMap<usize, u8> = HashMap::new();
    let mut out = vec![];
    let mut p = 0usize;
    while p + 8 <= d.len() {
        let len = u32::from_le_bytes(d[p..p + 4].try_into().unwrap()) as usize;
        if len == 0 || len == 0xFFFF_FFFF { break; }
        let id_pos = p + 4;
        let id = u32::from_le_bytes(d[id_pos..id_pos + 4].try_into().unwrap());
        let next = id_pos + len;
        if next > d.len() { break; }
        if id == 0 {
            // CIE
            let mut q = id_pos + 5; // id + version
            let aug_start = q;
            while d[q] != 0 { q += 1; }
            let aug = String::from_utf8_lossy(&d[aug_start..q]).to_string();
            q += 1;
            read_uleb(&d, &mut q); // code align
            read_uleb(&d, &mut q); // data align (sleb, solo se saltea)
            read_uleb(&d, &mut q); // return reg
            let mut enc = 0u8;
            if aug.starts_with('z') {
                read_uleb(&d, &mut q);
                for c in aug.chars().skip(1) {
                    match c {
                        'R' => { enc = d[q]; q += 1; }
                        'P' => { let pe = d[q]; q += 1; q += if pe & 0x0F == 0x03 || pe & 0x0F == 0x0B || pe == 0 { 4 } else { 4 }; }
                        'L' => { q += 1; }
                        _ => {}
                    }
                }
            }
            cie_enc.insert(p, enc);
        } else {
            let cie = id_pos - id as usize;
            let enc = *cie_enc.get(&cie).unwrap_or(&0);
            let fpos = id_pos + 4;
            let raw = u32::from_le_bytes(d[fpos..fpos + 4].try_into().unwrap());
            let mut v = raw;
            if enc & 0x70 == 0x10 { v = raw.wrapping_add(base + fpos as u32); }
            out.push(v);
        }
        p = next;
    }
    out
}

pub fn analyze(elf: &Elf) -> Analysis {
    let init = elf.section(".init").expect(".init");
    let fini = elf.section(".fini").expect(".fini");
    let code_start = init.addr;
    let code_end = fini.addr + fini.size;
    let n = ((code_end - code_start) / 4) as usize;
    let w: Vec<u32> = (0..n).map(|i| elf.r32(code_start + 4 * i as u32)).collect();
    let in_code = |a: u32| a >= code_start && a < code_end && a & 3 == 0;
    let at = |a: u32| w[((a - code_start) / 4) as usize];
    let mut stats: BTreeMap<&'static str, usize> = BTreeMap::new();

    let mut strong: BTreeSet<u32> = BTreeSet::new();
    strong.insert(code_start);
    strong.insert(fini.addr);
    strong.insert(elf.entry);
    if let Some(t) = elf.section(".text") { strong.insert(t.addr); }
    for name in [".ctors", ".dtors"] {
        if let Some(s) = elf.section(name) {
            for i in 0..s.size / 4 {
                let v = elf.r32(s.addr + 4 * i);
                if in_code(v) { strong.insert(v); *stats.entry("semillas ctors/dtors").or_default() += 1; }
            }
        }
    }
    for v in eh_frame_starts(elf) {
        if in_code(v) { strong.insert(v); *stats.entry("semillas .eh_frame").or_default() += 1; }
    }
    for i in 0..n {
        let pc = code_start + 4 * i as u32;
        if w[i] >> 26 == 3 {
            let t = branch_target(pc, w[i]).unwrap();
            if in_code(t) { strong.insert(t); }
        }
    }
    stats.insert("semillas fuertes", strong.len());

    // Tablas de saltos (patrón GCC: sltiu N; ... lui hi; addu; lw rX, lo(..); jr rX)
    let mut jump_tables: HashMap<u32, Vec<u32>> = HashMap::new();
    let mut jt_targets: HashSet<u32> = HashSet::new();
    for i in 0..n {
        let x = w[i];
        if x >> 26 != 0 || x & 0x3F != 8 { continue; }
        let rx = (x >> 21) & 31;
        if rx == 31 { continue; }
        let pc = code_start + 4 * i as u32;
        let lo = i.saturating_sub(48);
        // lw rX, imm(base)
        let Some(lwi) = (lo..i).rev().find(|&j| w[j] >> 26 == 0x23 && (w[j] >> 16) & 31 == rx) else { continue };
        let lw_imm = simm(w[lwi]);
        // cota N: se prefieren los sltiu sobre el registro índice (el que se escala con
        // "sll x, idx, 2"), del mayor al menor; si no hay, el sltiu más cercano. Puede haber
        // varios (p. ej. "idx < 7" y después "idx < 3" para otro caso del switch).
        let idx_reg = (lo..lwi).rev().find_map(|j| if w[j] >> 26 == 0 && w[j] & 0x3F == 0 && (w[j] >> 6) & 31 == 2 && w[j] != 0 { Some((w[j] >> 16) & 31) } else { None });
        let mut bounds: Vec<u32> = match idx_reg {
            Some(ir) => (lo..lwi).filter(|&j| w[j] >> 26 == 0x0B && (w[j] >> 21) & 31 == ir).map(|j| w[j] & 0xFFFF).collect(),
            None => vec![],
        };
        bounds.sort_unstable_by(|a, b| b.cmp(a));
        if let Some(b) = (lo..lwi).rev().find_map(|j| if w[j] >> 26 == 0x0B { Some(w[j] & 0xFFFF) } else { None }) { bounds.push(b); }
        let mut found = None;
        for nent in bounds {
        if nent == 0 || nent > 4096 { continue; }
        // candidatos de base: lui (+ addiu opcional)
        for j in (lo..lwi).rev() {
            if w[j] >> 26 != 0x0F { continue; }
            let r = (w[j] >> 16) & 31;
            let mut base = (w[j] & 0xFFFF) << 16;
            for k in j + 1..lwi {
                if w[k] >> 26 == 0x09 && (w[k] >> 21) & 31 == r { base = base.wrapping_add(simm(w[k]) as u32); break; }
            }
            let table = base.wrapping_add(lw_imm as u32);
            if !elf.in_image(table) || !elf.in_image(table + 4 * (nent - 1)) { continue; }
            let ents: Vec<u32> = (0..nent).map(|e| elf.r32(table + 4 * e)).collect();
            if ents.iter().all(|&t| in_code(t) && t.abs_diff(pc) < 0x40000) { found = Some(ents); break; }
        }
        if found.is_some() { break; }
        }
        // Variante: el bloque del jr empieza en una etiqueta a la que se llega por una rama
        // condicional que lleva la cota (sltiu) y el lui de la base, a veces en su delay slot:
        //   sltiu t, idx, N ; bne t, zr, L ; lui r, hi   ...   L: sll ; addiu r, r, lo ; addu ; lw ; jr
        if found.is_none() {
            let uncond_at = |j: usize| { let y = w[j]; (y >> 26 == 0 && y & 0x3F == 8) || y >> 26 == 2 || (y >> 26 == 4 && (y >> 21) & 31 == (y >> 16) & 31) };
            let start = (lo.max(2)..=lwi).rev().find(|&j| uncond_at(j - 2));
            if let Some(s) = start {
                let s_pc = code_start + 4 * s as u32;
                // addiu r, r, lo dentro del bloque [s, lwi)
                let adds: Vec<(u32, i32)> = (s..lwi).filter(|&k| w[k] >> 26 == 0x09 && (w[k] >> 21) & 31 == (w[k] >> 16) & 31)
                    .map(|k| ((w[k] >> 16) & 31, simm(w[k]))).collect();
                let lo_b = i.saturating_sub(0x10000);
                let hi_b = (i + 0x10000).min(n);
                'br: for b in lo_b..hi_b {
                    let y = w[b];
                    let op = y >> 26;
                    let is_br = matches!(op, 4 | 5 | 6 | 7 | 0x14 | 0x15 | 0x16 | 0x17) || (op == 1 && (y >> 16) & 0x1E == 0);
                    if !is_br { continue; }
                    let t = (code_start + 4 * (b as u32 + 1)).wrapping_add((simm(y) as u32) << 2);
                    if t != s_pc { continue; }
                    let wlo = b.saturating_sub(16);
                    let mut bs: Vec<u32> = (wlo..b).filter(|&j| w[j] >> 26 == 0x0B).map(|j| w[j] & 0xFFFF).collect();
                    bs.sort_unstable_by(|a, c| c.cmp(a));
                    for nent in bs {
                        if nent == 0 || nent > 4096 { continue; }
                        for j in (wlo..(b + 2).min(n)).rev() {
                            if w[j] >> 26 != 0x0F { continue; }
                            let r = (w[j] >> 16) & 31;
                            let mut base = (w[j] & 0xFFFF) << 16;
                            if let Some(&(_, a)) = adds.iter().find(|(ar, _)| *ar == r) { base = base.wrapping_add(a as u32); }
                            let table = base.wrapping_add(lw_imm as u32);
                            if !elf.in_image(table) || !elf.in_image(table + 4 * (nent - 1)) { continue; }
                            let ents: Vec<u32> = (0..nent).map(|e| elf.r32(table + 4 * e)).collect();
                            if ents.iter().all(|&t| in_code(t) && t.abs_diff(pc) < 0x40000) {
                                found = Some(ents);
                                *stats.entry("tablas de saltos (cota en la rama de entrada)").or_default() += 1;
                                break 'br;
                            }
                        }
                    }
                }
            }
        }
        if let Some(ents) = found {
            for &t in &ents { jt_targets.insert(t); }
            jump_tables.insert(pc, ents);
        }
    }
    stats.insert("tablas de saltos", jump_tables.len());

    // Plausibilidad de un inicio de función: prólogo "addiu sp, sp, -N" o justo después de una
    // transferencia incondicional (jr ra / j / b) con su delay slot.
    let uncond = |x: u32| (x >> 26 == 0 && x & 0x3F == 8) || x >> 26 == 2 || (x >> 26 == 4 && (x >> 21) & 31 == (x >> 16) & 31);
    let plausible = |t: u32| {
        let x = at(t);
        let prologue = x >> 16 == 0x27BD && (x & 0x8000) != 0;
        prologue || t == code_start || (t >= code_start + 8 && uncond(at(t - 8)))
    };

    // Semillas débiles
    let mut weak: BTreeSet<u32> = BTreeSet::new();
    let mut rejected = 0usize;
    for name in [".rodata", ".data", ".sceStub.text"] {
        if let Some(s) = elf.section(name) {
            for i in 0..s.size / 4 {
                let v = elf.r32(s.addr + 4 * i);
                if in_code(v) && !jt_targets.contains(&v) && !strong.contains(&v) {
                    if plausible(v) { weak.insert(v); } else { rejected += 1; }
                }
            }
        }
    }
    let data_weak = weak.len();
    for i in 0..n {
        if w[i] >> 26 != 0x0F { continue; }
        let r = (w[i] >> 16) & 31;
        for k in i + 1..(i + 32).min(n) {   // el compilador a veces separa lui y addiu (p. ej. antes de un salto de cola)
            let y = w[k];
            if (y >> 26 == 0x09 || y >> 26 == 0x0D) && (y >> 21) & 31 == r {
                let v = if y >> 26 == 0x09 { ((w[i] & 0xFFFF) << 16).wrapping_add(simm(y) as u32) } else { ((w[i] & 0xFFFF) << 16) | (y & 0xFFFF) };
                if in_code(v) && !jt_targets.contains(&v) && !strong.contains(&v) {
                    if plausible(v) { weak.insert(v); } else { rejected += 1; }
                }
                break;
            }
            if (y >> 16) & 31 == r && y >> 26 != 0x2B && y >> 26 != 0x29 && y >> 26 != 0x28 { break; }
            if y >> 26 == 0 && (y >> 11) & 31 == r { break; }   // instrucción R que escribe rd
        }
    }
    // Funciones a las que solo se llega por punteros calculados en tiempo de ejecución (vtables
    // armadas en el heap, tablas de callbacks): un prólogo "addiu sp, sp, -N" justo después de
    // "jr ra" + delay slot es casi siempre el inicio de otra función. Semilla débil: si una rama
    // condicional demuestra que es parte de la función anterior, la fusión la descarta.
    let mut prologue_weak = 0usize;
    for i in 2..n {
        let x = w[i];
        if x >> 16 == 0x27BD && (x & 0x8000) != 0 && w[i - 2] == 0x03E0_0008 {
            let v = code_start + 4 * i as u32;
            if !jt_targets.contains(&v) && !strong.contains(&v) && weak.insert(v) { prologue_weak += 1; }
        }
    }
    stats.insert("semillas débiles (prólogo tras jr ra)", prologue_weak);
    // Funciones hoja (sin marco de pila) a las que solo se llega por puntero: código después de
    // "jr ra" + delay slot al que ninguna rama ni salto directo llega. No puede ser la
    // continuación de la función anterior, así que solo se entra ahí por un puntero.
    let mut direct_targets: BTreeSet<u32> = BTreeSet::new();
    for i in 0..n {
        let pc = code_start + 4 * i as u32;
        if let Some(t) = branch_target(pc, w[i]) { direct_targets.insert(t); }
    }
    let mut leaf_weak = 0usize;
    for i in 2..n {
        let v = code_start + 4 * i as u32;
        if w[i - 2] == 0x03E0_0008 && w[i] != 0 && !direct_targets.contains(&v) && !jt_targets.contains(&v)
            && !strong.contains(&v) && weak.insert(v) { leaf_weak += 1; }
    }
    stats.insert("semillas débiles (código sin ramas tras jr ra)", leaf_weak);
    stats.insert("semillas débiles (datos)", data_weak);
    stats.insert("semillas débiles (total)", weak.len());
    stats.insert("semillas débiles no plausibles", rejected);

    // Fusión: solo ramas CONDICIONALES y tablas de saltos prueban que dos rangos son la misma
    // función. Las incondicionales (j/b) pueden ser saltos de cola y se resuelven con entradas
    // secundarias.
    let is_cond = |x: u32| { let op = x >> 26; op != 2 && op != 3 && !uncond(x) && !(op == 1 && (x >> 21) & 31 == 0 && (x >> 16) & 31 == 1) };
    let mut starts: BTreeSet<u32> = strong.union(&weak).cloned().collect();
    let mut removed = 0;
    loop {
        let list: Vec<u32> = starts.iter().cloned().collect();
        let mut to_remove: BTreeSet<u32> = BTreeSet::new();
        for (fi, &s) in list.iter().enumerate() {
            let e = *list.get(fi + 1).unwrap_or(&code_end);
            let mut a = s;
            while a < e {
                let x = at(a);
                let mut targets: Vec<u32> = vec![];
                if is_cond(x) { if let Some(t) = branch_target(a, x) { if (x >> 26) != 1 || (x >> 16) & 0x10 == 0 { targets.push(t); } } }
                if let Some(ents) = jump_tables.get(&a) { targets.extend(ents.iter().cloned()); }
                for t in targets {
                    if in_code(t) && (t >= e || t < s) {
                        let (lo, hi) = if t >= e { (e, t) } else { (t + 1, s) };
                        let mut blocked = false;
                        for &ws in starts.range(lo..=hi) { if !weak.contains(&ws) { blocked = true; } }
                        if !blocked { for &ws in starts.range(lo..=hi) { if ws != s { to_remove.insert(ws); } } }
                        else if std::env::var("PSPRECOMP_DEBUG").is_ok() { eprintln!("rama condicional cruza inicio fuerte: 0x{a:08X} -> 0x{t:08X} (func 0x{s:08X})"); }
                    }
                }
                a += 4;
            }
        }
        if to_remove.is_empty() { break; }
        removed += to_remove.len();
        for r in to_remove { starts.remove(&r); }
    }
    stats.insert("semillas débiles descartadas", removed);

    let list: Vec<u32> = starts.iter().cloned().collect();
    let funcs: Vec<Func> = list.iter().enumerate().map(|(i, &s)| Func { start: s, end: *list.get(i + 1).unwrap_or(&code_end) }).collect();

    // Entradas secundarias: destinos de saltos (o de tablas) que caen en medio de otra función.
    let mut secondary: BTreeMap<u32, u32> = BTreeMap::new();
    for f in &funcs {
        let mut a = f.start;
        while a < f.end {
            let x = at(a);
            let mut targets: Vec<u32> = vec![];
            if x >> 26 != 3 { if let Some(t) = branch_target(a, x) { targets.push(t); } }
            if let Some(ents) = jump_tables.get(&a) { targets.extend(ents.iter().cloned()); }
            for t in targets {
                if in_code(t) && (t < f.start || t >= f.end) && !starts.contains(&t) {
                    let owner = *starts.range(..=t).next_back().unwrap();
                    secondary.insert(t, owner);
                }
            }
            a += 4;
        }
    }
    stats.insert("entradas secundarias", secondary.len());
    stats.insert("funciones", funcs.len());
    Analysis { code_start, code_end, funcs, starts, secondary, jump_tables, stats }
}
