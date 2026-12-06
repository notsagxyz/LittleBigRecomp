//! Traducción del VFPU (unidad vectorial de la PSP) a C.
//!
//! Cada instrucción se convierte en un bloque C con temporales por carril: primero se leen
//! todas las fuentes y después se escriben los destinos (así vd puede solaparse con vs/vt).
//! Los prefijos (vpfxs/vpfxt/vpfxd) se resuelven en tiempo de recompilación: el generador
//! recuerda el último prefijo visto y lo aplica a la siguiente instrucción VFPU.
//!
//! Registros: índice lógico de 7 bits = mtx*4 + col + fila*32 (el mismo que usan mfv/mtv),
//! así `c->v[i]` no necesita tablas de traducción.
//!
//! Semántica tomada de la documentación del hardware y del intérprete de PPSSPP (solo como
//! referencia); se omiten rarezas de carriles inválidos que los juegos no usan.

use crate::analyze::simm;
use std::fmt::Write as _;

#[derive(Clone, Copy)]
pub struct Prefix { pub s: u32, pub t: u32, pub d: u32 }
impl Default for Prefix { fn default() -> Self { Prefix { s: 0xE4, t: 0xE4, d: 0 } } }
impl Prefix { pub fn is_default(&self) -> bool { self.s == 0xE4 && self.t == 0xE4 && self.d == 0 } }

/// Tamaño de vector/matriz codificado en los bits 7 y 15.
fn vsize(x: u32) -> usize { (((x >> 7) & 1) + ((x >> 14) & 2) + 1) as usize }
fn vd(x: u32) -> u32 { x & 0x7F }
fn vs(x: u32) -> u32 { (x >> 8) & 0x7F }
fn vt(x: u32) -> u32 { (x >> 16) & 0x7F }

pub fn vregs(reg: u32, n: usize) -> Vec<u32> {
    let mtx = (reg >> 2) & 7;
    let col = reg & 3;
    let (row, transpose) = match n {
        1 => ((reg >> 5) & 3, false),
        2 | 4 => ((reg >> 5) & 2, (reg >> 5) & 1 != 0),
        _ => ((reg >> 6) & 1, (reg >> 5) & 1 != 0),
    };
    (0..n as u32).map(|i| {
        if transpose { mtx * 4 + ((row + i) & 3) + col * 32 } else { mtx * 4 + col + ((row + i) & 3) * 32 }
    }).collect()
}

/// m[a*4+b] como en ReadMatrix: a = columna relativa, b = fila relativa (sin transponer).
pub fn mregs(reg: u32, n: usize) -> [u32; 16] {
    let mtx = (reg >> 2) & 7;
    let col = reg & 3;
    let (row, transpose) = match n {
        1 => ((reg >> 5) & 3, false),
        2 | 4 => ((reg >> 5) & 2, (reg >> 5) & 1 != 0),
        _ => ((reg >> 6) & 1, (reg >> 5) & 1 != 0),
    };
    let mut m = [0u32; 16];
    for i in 0..n as u32 {
        for j in 0..n as u32 {
            let idx = if transpose { mtx * 4 + ((row + i) & 3) + ((col + j) & 3) * 32 } else { mtx * 4 + ((col + j) & 3) + ((row + i) & 3) * 32 };
            m[(j * 4 + i) as usize] = idx;
        }
    }
    m
}

const PFX_CONST: [&str; 8] = ["0.0f", "1.0f", "2.0f", "0.5f", "3.0f", "(1.0f/3.0f)", "0.25f", "(1.0f/6.0f)"];
const CST: [&str; 20] = [
    "0.0f", "FLT_MAX", "1.41421356237f", "0.70710678118f", "1.12837916709f", "0.63661977236f",
    "0.31830988618f", "0.78539816339f", "1.57079632679f", "3.14159265358f", "2.71828182845f",
    "1.44269504088f", "0.43429448190f", "0.69314718055f", "2.30258509299f", "6.28318530717f",
    "0.52359877559f", "0.30102999566f", "3.32192809488f", "0.86602540378f",
];

fn fv(r: u32) -> String { format!("c->v[{r}]") }

/// Expresión del carril i de una fuente con prefijo de swizzle.
fn src_lane(reg: u32, n: usize, pfx: u32, i: usize) -> String {
    let regs = vregs(reg, n);
    if pfx == 0xE4 { return fv(regs[i]); }
    let swz = ((pfx >> (i * 2)) & 3) as usize;
    let abs = (pfx >> (8 + i)) & 1 != 0;
    let cst = (pfx >> (12 + i)) & 1 != 0;
    let neg = (pfx >> (16 + i)) & 1 != 0;
    let mut e = if cst {
        PFX_CONST[swz + if abs { 4 } else { 0 }].to_string()
    } else {
        let r = if swz < n { regs[swz] } else { vregs(reg, 4)[swz] };
        if abs { format!("fabsf({})", fv(r)) } else { fv(r) }
    };
    if neg { e = format!("(-{e})"); }
    e
}

/// Escribe los temporales d0..d(n-1) aplicando el prefijo de destino (saturación y máscara).
fn write_dst(out: &mut String, reg: u32, n: usize, dp: u32, int: bool) {
    let regs = vregs(reg, n);
    for i in 0..n {
        if (dp >> (8 + i)) & 1 != 0 { continue; } // carril enmascarado
        let sat = (dp >> (i * 2)) & 3;
        if int {
            let _ = write!(out, " VSU(c, {}, d{i});", regs[i]);
        } else {
            let v = match sat { 1 => format!("VSAT0(d{i})"), 3 => format!("VSAT1(d{i})"), _ => format!("d{i}") };
            let _ = write!(out, " c->v[{}] = {v};", regs[i]);
        }
    }
}

fn lanes(prefix: &str, n: usize, f: impl Fn(usize) -> String) -> String {
    let parts: Vec<String> = (0..n).map(|i| format!("{prefix}{i} = {}", f(i))).collect();
    parts.join(", ")
}

pub enum Out { Code(String), Prefix, Unimpl }

/// Traduce una instrucción VFPU. `p` es el prefijo pendiente (se consume).
pub fn translate(pc: u32, x: u32, p: Prefix, base_expr: &str) -> Out {
    let op = x >> 26;
    let n = vsize(x);
    let mut o = String::from("{ ");
    match op {
        // ---------- cargas / almacenamientos ----------
        0x32 | 0x3A => {
            let reg = ((x >> 16) & 31) | ((x & 3) << 5);
            let a = format!("({base_expr} + 0x{:X}u)", simm(x & 0xFFFC) as u32);
            if op == 0x32 { let _ = write!(o, "VSU(c, {reg}, LW(c, {a}));"); } else { let _ = write!(o, "SW(c, {a}, VU(c, {reg}));"); }
        }
        0x36 | 0x3E => {
            let reg = ((x >> 16) & 31) | ((x & 1) << 5);
            let r = vregs(reg, 4);
            let _ = write!(o, "uint32_t a = {base_expr} + 0x{:X}u;", simm(x & 0xFFFC) as u32);
            for i in 0..4 {
                if op == 0x36 { let _ = write!(o, " VSU(c, {}, LW(c, a + {}));", r[i], i * 4); }
                else { let _ = write!(o, " SW(c, a + {}, VU(c, {}));", i * 4, r[i]); }
            }
        }
        0x35 | 0x3D => {
            let reg = ((x >> 16) & 31) | ((x & 1) << 5);
            let r = vregs(reg, 4);
            let f = match (op, (x >> 1) & 1) { (0x35, 0) => "vfpu_lvl", (0x35, _) => "vfpu_lvr", (_, 0) => "vfpu_svl", _ => "vfpu_svr" };
            let _ = write!(o, "{f}(c, {base_expr} + 0x{:X}u, {}, {}, {}, {});", simm(x & 0xFFFC) as u32, r[0], r[1], r[2], r[3]);
        }
        // ---------- movimientos con registros enteros ----------
        0x12 => {
            let rt = (x >> 16) & 31;
            let imm = x & 0xFF;
            match (x >> 21) & 31 {
                3 => {
                    if rt == 0 { return Out::Code("/* mfv a r0 */".into()); }
                    if imm < 128 { let _ = write!(o, "c->r[{rt}] = VU(c, {imm});"); }
                    else if imm < 144 { let _ = write!(o, "c->r[{rt}] = c->vcr[{}];", imm - 128); }
                    else { return Out::Unimpl; }
                }
                7 => {
                    let src = if rt == 0 { "0u".to_string() } else { format!("c->r[{rt}]") };
                    if imm < 128 { let _ = write!(o, "VSU(c, {imm}, {src});"); }
                    else if imm < 144 { let _ = write!(o, "c->vcr[{}] = {src}; /* mtvc */", imm - 128); }
                    else { return Out::Unimpl; }
                }
                _ => return Out::Unimpl,
            }
        }
        // ---------- VFPU0: vadd / vsub / vdiv ----------
        0x18 => {
            let sym = match (x >> 23) & 7 { 0 => "+", 1 => "-", 7 => "/", _ => return Out::Unimpl };
            let _ = write!(o, "float {}, {}; float {};", lanes("s", n, |i| src_lane(vs(x), n, p.s, i)), lanes("t", n, |i| src_lane(vt(x), n, p.t, i)), lanes("d", n, |i| format!("s{i} {sym} t{i}")));
            write_dst(&mut o, vd(x), n, p.d, false);
        }
        // ---------- VFPU1: vmul / vdot / vscl / vhdp / vcrs / vdet ----------
        0x19 => {
            let sub = (x >> 23) & 7;
            match sub {
                0 => {
                    let _ = write!(o, "float {}, {}; float {};", lanes("s", n, |i| src_lane(vs(x), n, p.s, i)), lanes("t", n, |i| src_lane(vt(x), n, p.t, i)), lanes("d", n, |i| format!("s{i} * t{i}")));
                    write_dst(&mut o, vd(x), n, p.d, false);
                }
                1 | 4 => {
                    let _ = write!(o, "float {}, {};", lanes("s", n, |i| src_lane(vs(x), n, p.s, i)), lanes("t", n, |i| src_lane(vt(x), n, p.t, i)));
                    let terms: Vec<String> = (0..n).map(|i| if sub == 4 && i == n - 1 { format!("t{i}") } else { format!("s{i} * t{i}") }).collect();
                    let _ = write!(o, " float d0 = {};", terms.join(" + "));
                    write_dst(&mut o, vd(x), 1, p.d, false);
                }
                2 => {
                    let _ = write!(o, "float {}; float t = {}; float {};", lanes("s", n, |i| src_lane(vs(x), n, p.s, i)), fv(vt(x)), lanes("d", n, |i| format!("s{i} * t")));
                    write_dst(&mut o, vd(x), n, p.d, false);
                }
                5 if n == 3 => {
                    let _ = write!(o, "float {}, {};", lanes("s", 3, |i| src_lane(vs(x), 3, p.s, i)), lanes("t", 3, |i| src_lane(vt(x), 3, p.t, i)));
                    let _ = write!(o, " float d0 = s1 * t2 - s2 * t1, d1 = s2 * t0 - s0 * t2, d2 = s0 * t1 - s1 * t0;");
                    write_dst(&mut o, vd(x), 3, p.d, false);
                }
                6 if n == 2 => {
                    let _ = write!(o, "float {}, {};", lanes("s", 2, |i| src_lane(vs(x), 2, p.s, i)), lanes("t", 2, |i| src_lane(vt(x), 2, p.t, i)));
                    let _ = write!(o, " float d0 = s0 * t1 - s1 * t0;");
                    write_dst(&mut o, vd(x), 1, p.d, false);
                }
                _ => return Out::Unimpl,
            }
        }
        // ---------- VFPU3: vcmp / vmin / vmax / vscmp / vsge / vslt ----------
        0x1B => {
            let sub = (x >> 23) & 7;
            let _ = write!(o, "float {}, {};", lanes("s", n, |i| src_lane(vs(x), n, p.s, i)), lanes("t", n, |i| src_lane(vt(x), n, p.t, i)));
            match sub {
                0 => {
                    let cond = x & 0xF;
                    let _ = write!(o, " uint32_t cc = 0;");
                    for i in 0..n {
                        let e = match cond {
                            0 => "0".to_string(), 1 => format!("s{i} == t{i}"), 2 => format!("s{i} < t{i}"), 3 => format!("s{i} <= t{i}"),
                            4 => "1".to_string(), 5 => format!("s{i} != t{i}"), 6 => format!("s{i} >= t{i}"), 7 => format!("s{i} > t{i}"),
                            8 => format!("s{i} == 0.0f"), 9 => format!("isnan(s{i})"), 10 => format!("isinf(s{i})"), 11 => format!("!isfinite(s{i})"),
                            12 => format!("s{i} != 0.0f"), 13 => format!("!isnan(s{i})"), 14 => format!("!isinf(s{i})"), _ => format!("isfinite(s{i})"),
                        };
                        let _ = write!(o, " cc |= (uint32_t)({e}) << {i};");
                    }
                    let all = (1u32 << n) - 1;
                    let aff = all | 0x30;
                    let _ = write!(o, " cc |= (cc ? 0x10u : 0u) | ((cc & 0x{all:X}u) == 0x{all:X}u ? 0x20u : 0u); c->vcr[3] = (c->vcr[3] & ~0x{aff:X}u) | cc;");
                    o.push_str(" }");
                    return Out::Code(o);
                }
                2 | 3 => { let f = if sub == 2 { "vfpu_min" } else { "vfpu_max" }; let _ = write!(o, " float {};", lanes("d", n, |i| format!("{f}(s{i}, t{i})"))); }
                5 => { let _ = write!(o, " float {};", lanes("d", n, |i| format!("(float)((s{i} > t{i}) - (s{i} < t{i}))"))); }
                6 => { let _ = write!(o, " float {};", lanes("d", n, |i| format!("(s{i} >= t{i}) ? 1.0f : 0.0f"))); }
                7 => { let _ = write!(o, " float {};", lanes("d", n, |i| format!("(s{i} < t{i}) ? 1.0f : 0.0f"))); }
                _ => return Out::Unimpl,
            }
            let dp = if sub >= 6 { p.d & 0xF00 } else { p.d };
            write_dst(&mut o, vd(x), n, dp, false);
        }
        // ---------- VFPU4/7/9 y conversiones ----------
        0x34 => {
            let idx = (x >> 21) & 31;
            let sub = (x >> 16) & 31;
            let s = |i| src_lane(vs(x), n, p.s, i);
            match idx {
                0 => {
                    let f: Box<dyn Fn(usize) -> String + '_> = match sub {
                        0 | 1 | 2 => {
                            let pp = match sub { 1 => p.s | 0xF00, 2 => p.s ^ 0xF0000, _ => p.s };
                            let _ = write!(o, "float {};", lanes("d", n, |i| src_lane(vs(x), n, pp, i)));
                            write_dst(&mut o, vd(x), n, p.d, false);
                            o.push_str(" }");
                            return Out::Code(o);
                        }
                        3 => {
                            let offmask = if n >= 3 { 3 } else { 1 };
                            let off = (vd(x) & offmask) as usize;
                            Box::new(move |i| if off == (i & offmask as usize) { "1.0f".into() } else { "0.0f".into() })
                        }
                        6 => Box::new(|_| "0.0f".into()),
                        7 => Box::new(|_| "1.0f".into()),
                        4 => Box::new(move |i| format!("VSAT0({})", s(i))),
                        5 => Box::new(move |i| format!("VSAT1({})", s(i))),
                        16 => Box::new(move |i| format!("1.0f / {}", s(i))),
                        17 => Box::new(move |i| format!("vfpu_rsqrt({})", s(i))),
                        18 => Box::new(move |i| format!("vfpu_sin({})", s(i))),
                        19 => Box::new(move |i| format!("vfpu_cos({})", s(i))),
                        20 => Box::new(move |i| format!("exp2f({})", s(i))),
                        21 => Box::new(move |i| format!("log2f({})", s(i))),
                        22 => Box::new(move |i| format!("vfpu_sqrt({})", s(i))),
                        23 => Box::new(move |i| format!("vfpu_asin({})", s(i))),
                        24 => Box::new(move |i| format!("-1.0f / {}", s(i))),
                        26 => Box::new(move |i| format!("-vfpu_sin({})", s(i))),
                        28 => Box::new(move |i| format!("1.0f / exp2f({})", s(i))),
                        _ => return Out::Unimpl,
                    };
                    let _ = write!(o, "float {};", lanes("d", n, |i| f(i)));
                    let dp = if sub == 5 { p.d & 0xF00 } else { p.d };
                    write_dst(&mut o, vd(x), n, dp, false);
                }
                1 => match sub {
                    19 => {
                        // vh2f: medio flotante -> flotante; el tamaño de salida se duplica
                        let r = vregs(vs(x), n);
                        let (on, ins): (usize, Vec<String>) = if n == 1 { (2, vec![format!("VU(c, {})", r[0])]) } else { (4, vec![format!("VU(c, {})", r[0]), format!("VU(c, {})", r[1])]) };
                        let _ = write!(o, "uint32_t {};", ins.iter().enumerate().map(|(i, e)| format!("s{i} = {e}")).collect::<Vec<_>>().join(", "));
                        let _ = write!(o, " float {};", lanes("d", on, |i| format!("vfpu_h2f((uint16_t)(s{} >> {}))", i / 2, (i % 2) * 16)));
                        write_dst(&mut o, vd(x), on, p.d, false);
                    }
                    18 => {
                        // vf2h: flotante -> medio flotante, empaquetado de a dos
                        let on = if n <= 2 { 1 } else { 2 };
                        let _ = write!(o, "float {};", lanes("s", 4.min(on * 2), |i| if i < n { s(i) } else { "0.0f".into() }));
                        let _ = write!(o, " uint32_t {};", lanes("d", on, |i| format!("(uint32_t)vfpu_f2h(s{}) | ((uint32_t)vfpu_f2h(s{}) << 16)", i * 2, i * 2 + 1)));
                        write_dst(&mut o, vd(x), on, p.d & 0xF00, true);
                    }
                    24..=27 => {
                        // vuc2i / vc2i / vus2i / vs2i: enteros empaquetados -> enteros de 32 bits
                        let r = vregs(vs(x), n);
                        let (on, exprs): (usize, Vec<String>) = match sub {
                            24 => (4, (0..4).map(|i| format!("((VU(c, {}) >> {}) & 0xFFu) * 0x01010101u >> 1", r[0], i * 8)).collect()),
                            25 => (4, (0..4).map(|i| format!("(VU(c, {}) >> {}) << 24", r[0], i * 8)).collect()),
                            26 | 27 => {
                                let on = if n == 1 { 2 } else { 4 };
                                let sh = if sub == 26 { 15 } else { 16 };
                                (on, (0..on).map(|i| format!("((VU(c, {}) >> {}) & 0xFFFFu) << {sh}", r[i / 2], (i % 2) * 16)).collect())
                            }
                            _ => unreachable!(),
                        };
                        let _ = write!(o, "uint32_t {};", lanes("d", on, |i| exprs[i].clone()));
                        write_dst(&mut o, vd(x), on, p.d & 0xF00, true);
                    }
                    28..=31 => {
                        // vi2uc / vi2c / vi2us / vi2s
                        let r4 = vregs(vs(x), n);
                        let lane = |i: usize| -> String { if i < n { format!("VU(c, {})", r4[i]) } else { "0u".into() } };
                        let (on, exprs): (usize, Vec<String>) = match sub {
                            28 => (1, vec![(0..4).map(|i| format!("((uint32_t)(((int32_t){} < 0 ? 0 : (int32_t){}) >> 23) & 0xFFu) << {}", lane(i), lane(i), i * 8)).collect::<Vec<_>>().join(" | ")]),
                            29 => (1, vec![(0..4).map(|i| format!("(({} >> 24) << {})", lane(i), i * 8)).collect::<Vec<_>>().join(" | ")]),
                            _ => {
                                let on = if n <= 2 { 1 } else { 2 };
                                let e = (0..on).map(|i| {
                                    if sub == 31 { format!("({} >> 16) | (({} >> 16) << 16)", lane(i * 2), lane(i * 2 + 1)) }
                                    else { format!("(uint32_t)(((int32_t){a} < 0 ? 0 : (int32_t){a}) >> 15) | ((uint32_t)(((int32_t){b} < 0 ? 0 : (int32_t){b}) >> 15) << 16)", a = lane(i * 2), b = lane(i * 2 + 1)) }
                                }).collect();
                                (on, e)
                            }
                        };
                        let _ = write!(o, "uint32_t {};", lanes("d", on, |i| exprs[i].clone()));
                        write_dst(&mut o, vd(x), on, p.d & 0xF00, true);
                    }
                    _ => return Out::Unimpl,
                },
                2 => match sub {
                    4 => {
                        let _ = write!(o, "float {};", lanes("d", n, |i| format!("1.0f - {}", src_lane(vs(x), n, p.s, i))));
                        write_dst(&mut o, vd(x), n, p.d, false);
                    }
                    10 => {
                        let _ = write!(o, "float {};", lanes("d", n, |i| format!("vfpu_sgn({})", s(i))));
                        write_dst(&mut o, vd(x), n, p.d, false);
                    }
                    6 | 7 => {
                        // vfad (suma) / vavg (promedio)
                        let terms: Vec<String> = (0..n).map(|i| s(i)).collect();
                        let e = if sub == 6 { terms.join(" + ") } else { format!("({}) / {}.0f", terms.join(" + "), n) };
                        let _ = write!(o, "float d0 = {e};");
                        write_dst(&mut o, vd(x), 1, p.d, false);
                    }
                    _ => return Out::Unimpl,
                },
                3 => {
                    let Some(k) = CST.get(sub as usize) else { return Out::Unimpl };
                    let _ = write!(o, "float {};", lanes("d", n, |_| k.to_string()));
                    write_dst(&mut o, vd(x), n, p.d, false);
                }
                16..=19 => {
                    let f = ["vfpu_f2in", "vfpu_f2iz", "vfpu_f2iu", "vfpu_f2id"][(idx - 16) as usize];
                    let _ = write!(o, "uint32_t {};", lanes("d", n, |i| format!("{f}({}, {}.0f)", s(i), 1u64 << sub)));
                    write_dst(&mut o, vd(x), n, p.d & 0xF00, true);
                }
                20 => {
                    let r = vregs(vs(x), n);
                    let _ = write!(o, "float {};", lanes("d", n, |i| format!("(float)(int32_t)VU(c, {}) * (1.0f / {}.0f)", r[i], 1u64 << sub)));
                    write_dst(&mut o, vd(x), n, p.d, false);
                }
                21 => {
                    // vcmovt / vcmovf
                    let tf = (x >> 19) & 1;
                    let imm3 = (x >> 16) & 7;
                    let want = if tf == 0 { 1 } else { 0 };
                    let _ = write!(o, "float {};", lanes("s", n, |i| s(i)));
                    let dr = vregs(vd(x), n);
                    for i in 0..n {
                        if (p.d >> (8 + i)) & 1 != 0 { continue; }
                        let bit = if imm3 == 6 { i as u32 } else { imm3 };
                        let _ = write!(o, " if (((c->vcr[3] >> {bit}) & 1u) == {want}u) c->v[{}] = s{i};", dr[i]);
                    }
                }
                _ => return Out::Unimpl,
            }
        }
        // ---------- VFPU5: prefijos e inmediatos ----------
        0x37 => match (x >> 23) & 7 {
            0..=5 => return Out::Prefix,
            6 => {
                let _ = write!(o, "float d0 = {}.0f;", simm(x));
                write_dst(&mut o, vt(x), 1, p.d, false);
            }
            _ => {
                let _ = write!(o, "float d0 = vfpu_h2f(0x{:04X}u);", x & 0xFFFF);
                write_dst(&mut o, vt(x), 1, p.d, false);
            }
        },
        // ---------- VFPU6: matrices ----------
        0x3C => {
            let sub = (x >> 23) & 7;
            match sub {
                0 => {
                    let (s, t, d) = (mregs(vs(x), n), mregs(vt(x), n), mregs(vd(x), n));
                    let mut decl = Vec::new();
                    for a in 0..n { for b in 0..n {
                        let terms: Vec<String> = (0..n).map(|k| format!("{} * {}", fv(s[b * 4 + k]), fv(t[a * 4 + k]))).collect();
                        decl.push(format!("m{} = {}", a * 4 + b, terms.join(" + ")));
                    } }
                    let _ = write!(o, "float {};", decl.join(", "));
                    for a in 0..n { for b in 0..n { let _ = write!(o, " c->v[{}] = m{};", d[a * 4 + b], a * 4 + b); } }
                }
                1..=3 => {
                    let ins = sub as usize;
                    let tn = n.min(ins + 1);
                    let s = mregs(vs(x), ins + 1);
                    let t = vregs(vt(x), ins + 1);
                    let mut decl = Vec::new();
                    for i in 0..=ins {
                        let terms: Vec<String> = (0..=ins).filter_map(|k| {
                            if k < tn { Some(format!("{} * {}", fv(s[i * 4 + k]), fv(t[k]))) }
                            else if k == ins { Some(fv(s[i * 4 + k])) } else { None }
                        }).collect();
                        decl.push(format!("d{i} = {}", terms.join(" + ")));
                    }
                    let _ = write!(o, "float {};", decl.join(", "));
                    write_dst(&mut o, vd(x), ins + 1, 0, false);
                }
                4 => {
                    let (s, d) = (mregs(vs(x), n), mregs(vd(x), n));
                    let _ = write!(o, "float t = {};", fv(vt(x)));
                    let mut decl = Vec::new();
                    for a in 0..n { for b in 0..n { decl.push(format!("m{} = {} * t", a * 4 + b, fv(s[a * 4 + b]))); } }
                    let _ = write!(o, " float {};", decl.join(", "));
                    for a in 0..n { for b in 0..n { let _ = write!(o, " c->v[{}] = m{};", d[a * 4 + b], a * 4 + b); } }
                }
                5 => {
                    let _ = write!(o, "float {}, {};", lanes("s", n, |i| src_lane(vs(x), n, 0xE4, i)), lanes("t", n, |i| src_lane(vt(x), n, 0xE4, i)));
                    if n == 3 {
                        let _ = write!(o, " float d0 = s1 * t2 - s2 * t1, d1 = s2 * t0 - s0 * t2, d2 = s0 * t1 - s1 * t0;");
                    } else if n == 4 {
                        let _ = write!(o, " float d0 = s0 * t3 + s1 * t2 - s2 * t1 + s3 * t0, d1 = -s0 * t2 + s1 * t3 + s2 * t0 + s3 * t1, d2 = s0 * t1 - s1 * t0 + s2 * t3 + s3 * t2, d3 = -s0 * t0 - s1 * t1 - s2 * t2 + s3 * t3;");
                    } else { return Out::Unimpl; }
                    write_dst(&mut o, vd(x), n, p.d, false);
                }
                7 if (x >> 21) & 3 == 0 => {
                    let d = mregs(vd(x), n);
                    let s = mregs(vs(x), n);
                    let k = (x >> 16) & 0xF;
                    let mut decl = Vec::new();
                    for a in 0..n { for b in 0..n {
                        let e = match k { 0 => fv(s[a * 4 + b]), 3 => if a == b { "1.0f".into() } else { "0.0f".into() }, 6 => "0.0f".into(), 7 => "1.0f".into(), _ => return Out::Unimpl };
                        decl.push(format!("m{} = {e}", a * 4 + b));
                    } }
                    let _ = write!(o, "float {};", decl.join(", "));
                    for a in 0..n { for b in 0..n { let _ = write!(o, " c->v[{}] = m{};", d[a * 4 + b], a * 4 + b); } }
                }
                7 => {
                    // vrot: carriles de seno/coseno elegidos por el inmediato
                    let imm = (x >> 16) & 31;
                    let neg = imm & 0x10 != 0;
                    let sl = ((imm >> 2) & 3) as usize;
                    let cl = (imm & 3) as usize;
                    let _ = write!(o, "float a = {}; float sn = {}vfpu_sin(a), cs = vfpu_cos(a);", fv(vs(x)), if neg { "-" } else { "" });
                    let _ = write!(o, " float {};", lanes("d", n, |i| if sl == cl { "sn".into() } else if i == sl { "sn".into() } else if i == cl { "cs".into() } else { "0.0f".into() }));
                    let dp = p.d & !((3 << (cl * 2)) | (1 << (8 + cl)));
                    write_dst(&mut o, vd(x), n, dp, false);
                }
                _ => return Out::Unimpl,
            }
        }
        // vnop / vsync / vflush
        0x3F => return Out::Code("/* vnop/vsync/vflush */".into()),
        _ => return Out::Unimpl,
    }
    let _ = pc;
    o.push_str(" }");
    Out::Code(o)
}
