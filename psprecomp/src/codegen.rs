//! Generación de C a partir de las funciones descubiertas.
//! Cada función MIPS se convierte en `void f_XXXXXXXX(PspCtx* restrict c)`.
//! Las ramas internas son `goto`, `jal` es una llamada C directa, `jr ra` es `return`.

use crate::analyze::{branch_target, simm, Analysis, Func};
use crate::elf::Elf;
use crate::vfpu::{self, Out};
use std::collections::{BTreeMap, BTreeSet};
use std::fmt::Write as _;

pub struct Gen<'a> {
    pub elf: &'a Elf,
    pub an: &'a Analysis,
    pub stats: BTreeMap<String, usize>,
    /// Prefijo VFPU pendiente (vpfxs/t/d), resuelto en tiempo de recompilación.
    pub pfx: vfpu::Prefix,
    pub pfx_pending: bool,
    /// Direcciones de funciones reemplazadas por código nativo del runtime.
    pub overrides: BTreeSet<u32>,
}

fn rs(x: u32) -> u32 { (x >> 21) & 31 }
fn rt(x: u32) -> u32 { (x >> 16) & 31 }
fn rd(x: u32) -> u32 { (x >> 11) & 31 }
fn sa(x: u32) -> u32 { (x >> 6) & 31 }
fn r(n: u32) -> String { if n == 0 { "0u".into() } else { format!("c->r[{n}]") } }
fn set(n: u32, e: String) -> String { if n == 0 { "/* r0 */;".into() } else { format!("c->r[{n}] = {e};") } }
fn fr(n: u32) -> String { format!("c->f[{n}].f") }
fn fu(n: u32) -> String { format!("c->f[{n}].u") }
fn addr(x: u32) -> String { format!("({} + 0x{:X}u)", r(rs(x)), simm(x) as u32) }

impl<'a> Gen<'a> {
    fn bump(&mut self, k: &str) { *self.stats.entry(k.to_string()).or_default() += 1; }

    fn word(&self, a: u32) -> u32 { self.elf.r32(a) }

    /// Instrucción VFPU -> C. Los prefijos se acumulan y los consume la siguiente operación
    /// aritmética (las cargas/almacenamientos y mfv/mtv los dejan pendientes, como el hardware).
    fn vfpu(&mut self, pc: u32, x: u32) -> String {
        let base = r(rs(x));
        let op = x >> 26;
        match vfpu::translate(pc, x, self.pfx, &base) {
            Out::Prefix => {
                let data = x & 0xFFFFF;
                match (x >> 24) & 3 { 0 => self.pfx.s = data, 1 => self.pfx.t = data, _ => self.pfx.d = data & 0xFFF }
                self.pfx_pending = true;
                self.bump("vfpu prefijos");
                format!("/* vpfx 0x{data:05X} */")
            }
            Out::Code(s) => {
                self.bump("vfpu");
                let keeps = matches!(op, 0x12 | 0x32 | 0x35 | 0x36 | 0x3A | 0x3D | 0x3E | 0x3F);
                if !keeps && self.pfx_pending {
                    if op == 0x3C { self.bump("vfpu prefijo ignorado (matriz)"); }
                    self.pfx = Default::default();
                    self.pfx_pending = false;
                }
                s
            }
            Out::Unimpl => {
                self.bump("vfpu sin implementar");
                self.pfx = Default::default();
                self.pfx_pending = false;
                format!("vfpu_unimpl(c, 0x{pc:08X}u, 0x{x:08X}u);")
            }
        }
    }

    /// Instrucción sin control de flujo -> C. None si es de control.
    fn simple(&mut self, pc: u32, x: u32) -> Option<String> {
        let op = x >> 26;
        let imm = x & 0xFFFF;
        let si = simm(x);
        let s = match op {
            0 => {
                let f = x & 0x3F;
                match f {
                    0x00 => if x == 0 { "/* nop */".into() } else { set(rd(x), format!("{} << {}", r(rt(x)), sa(x))) },
                    0x02 => if rs(x) == 1 { set(rd(x), format!("ROTR32({}, {})", r(rt(x)), sa(x))) } else { set(rd(x), format!("{} >> {}", r(rt(x)), sa(x))) },
                    0x03 => set(rd(x), format!("(uint32_t)((int32_t){} >> {})", r(rt(x)), sa(x))),
                    0x04 => set(rd(x), format!("{} << ({} & 31)", r(rt(x)), r(rs(x)))),
                    0x06 => if sa(x) == 1 { set(rd(x), format!("ROTR32({}, {} & 31)", r(rt(x)), r(rs(x)))) } else { set(rd(x), format!("{} >> ({} & 31)", r(rt(x)), r(rs(x)))) },
                    0x07 => set(rd(x), format!("(uint32_t)((int32_t){} >> ({} & 31))", r(rt(x)), r(rs(x)))),
                    0x08 | 0x09 => return None,
                    0x0A => format!("if ({} == 0) {}", r(rt(x)), set(rd(x), r(rs(x)))),
                    0x0B => format!("if ({} != 0) {}", r(rt(x)), set(rd(x), r(rs(x)))),
                    0x0C => format!("rt_syscall(c, 0x{:08X}u, 0x{:X}u);", pc, (x >> 6) & 0xFFFFF),
                    0x0D => format!("rt_break(c, 0x{:08X}u);", pc),
                    0x0F => "/* sync */".into(),
                    0x10 => set(rd(x), "c->hi".into()),
                    0x11 => format!("c->hi = {};", r(rs(x))),
                    0x12 => set(rd(x), "c->lo".into()),
                    0x13 => format!("c->lo = {};", r(rs(x))),
                    0x16 => set(rd(x), format!("CLZ32({})", r(rs(x)))),
                    0x17 => set(rd(x), format!("CLZ32(~{})", r(rs(x)))),
                    0x18 => format!("{{ int64_t p = (int64_t)(int32_t){} * (int32_t){}; c->lo = (uint32_t)p; c->hi = (uint32_t)((uint64_t)p >> 32); }}", r(rs(x)), r(rt(x))),
                    0x19 => format!("{{ uint64_t p = (uint64_t){} * {}; c->lo = (uint32_t)p; c->hi = (uint32_t)(p >> 32); }}", r(rs(x)), r(rt(x))),
                    0x1A => format!("psp_div(c, {}, {});", r(rs(x)), r(rt(x))),
                    0x1B => format!("psp_divu(c, {}, {});", r(rs(x)), r(rt(x))),
                    0x1C => format!("MACC(c, +(int64_t)(int32_t){} * (int32_t){});", r(rs(x)), r(rt(x))),
                    0x1D => format!("MACCU(c, +(uint64_t){} * {});", r(rs(x)), r(rt(x))),
                    0x2E => format!("MACC(c, -(int64_t)(int32_t){} * (int32_t){});", r(rs(x)), r(rt(x))),
                    0x2F => format!("MACCU(c, -((uint64_t){} * {}));", r(rs(x)), r(rt(x))),
                    0x20 | 0x21 => set(rd(x), format!("{} + {}", r(rs(x)), r(rt(x)))),
                    0x22 | 0x23 => set(rd(x), format!("{} - {}", r(rs(x)), r(rt(x)))),
                    0x24 => set(rd(x), format!("{} & {}", r(rs(x)), r(rt(x)))),
                    0x25 => set(rd(x), format!("{} | {}", r(rs(x)), r(rt(x)))),
                    0x26 => set(rd(x), format!("{} ^ {}", r(rs(x)), r(rt(x)))),
                    0x27 => set(rd(x), format!("~({} | {})", r(rs(x)), r(rt(x)))),
                    0x2A => set(rd(x), format!("(int32_t){} < (int32_t){}", r(rs(x)), r(rt(x)))),
                    0x2B => set(rd(x), format!("{} < {}", r(rs(x)), r(rt(x)))),
                    0x2C => set(rd(x), format!("SMAX({}, {})", r(rs(x)), r(rt(x)))),
                    0x2D => set(rd(x), format!("SMIN({}, {})", r(rs(x)), r(rt(x)))),
                    _ => format!("rt_unknown(c, 0x{pc:08X}u, 0x{x:08X}u);"),
                }
            }
            1 | 2 | 3 | 4..=7 | 0x14..=0x17 => return None,
            0x08 | 0x09 => set(rt(x), format!("{} + 0x{:X}u", r(rs(x)), si as u32)),
            0x0A => set(rt(x), format!("(int32_t){} < {}", r(rs(x)), si)),
            0x0B => set(rt(x), format!("{} < 0x{:X}u", r(rs(x)), si as u32)),
            0x0C => set(rt(x), format!("{} & 0x{:X}u", r(rs(x)), imm)),
            0x0D => set(rt(x), format!("{} | 0x{:X}u", r(rs(x)), imm)),
            0x0E => set(rt(x), format!("{} ^ 0x{:X}u", r(rs(x)), imm)),
            0x0F => set(rt(x), format!("0x{:X}u", imm << 16)),
            0x11 => return self.cop1(pc, x),
            0x12 => {
                if rs(x) == 8 { return None; }
                self.vfpu(pc, x)
            }
            0x1C => match x & 0x3F {
                0x00 => format!("rt_unknown(c, 0x{pc:08X}u, 0x{x:08X}u); /* halt */"),
                _ => format!("rt_unknown(c, 0x{pc:08X}u, 0x{x:08X}u); /* special2 */"),
            },
            0x1F => match x & 0x3F {
                0x00 => { let size = rd(x) + 1; set(rt(x), format!("({} >> {}) & 0x{:X}u", r(rs(x)), sa(x), mask(size))) }
                0x04 => {
                    let pos = sa(x);
                    let size = rd(x) + 1 - pos;
                    let m = mask(size);
                    set(rt(x), format!("({} & 0x{:X}u) | (({} & 0x{:X}u) << {})", r(rt(x)), !(m << pos), r(rs(x)), m, pos))
                }
                0x20 => match sa(x) {
                    0x02 => set(rd(x), format!("WSBH({})", r(rt(x)))),
                    0x03 => set(rd(x), format!("BSWAP32({})", r(rt(x)))),
                    0x10 => set(rd(x), format!("(uint32_t)(int32_t)(int8_t){}", r(rt(x)))),
                    0x14 => set(rd(x), format!("BITREV32({})", r(rt(x)))),
                    0x18 => set(rd(x), format!("(uint32_t)(int32_t)(int16_t){}", r(rt(x)))),
                    _ => format!("rt_unknown(c, 0x{pc:08X}u, 0x{x:08X}u);"),
                },
                _ => format!("rt_unknown(c, 0x{pc:08X}u, 0x{x:08X}u);"),
            },
            0x20 => set(rt(x), format!("(uint32_t)(int32_t)(int8_t)LB(c, {})", addr(x))),
            0x21 => set(rt(x), format!("(uint32_t)(int32_t)(int16_t)LH(c, {})", addr(x))),
            0x22 => set(rt(x), format!("LWL(c, {}, {})", addr(x), r(rt(x)))),
            0x23 => set(rt(x), format!("LW(c, {})", addr(x))),
            0x24 => set(rt(x), format!("LB(c, {})", addr(x))),
            0x25 => set(rt(x), format!("LH(c, {})", addr(x))),
            0x26 => set(rt(x), format!("LWR(c, {}, {})", addr(x), r(rt(x)))),
            0x28 => format!("SB(c, {}, (uint8_t){});", addr(x), r(rt(x))),
            0x29 => format!("SH(c, {}, (uint16_t){});", addr(x), r(rt(x))),
            0x2A => format!("SWL(c, {}, {});", addr(x), r(rt(x))),
            0x2B => format!("SW(c, {}, {});", addr(x), r(rt(x))),
            0x2E => format!("SWR(c, {}, {});", addr(x), r(rt(x))),
            0x2F => "/* cache */".into(),
            0x30 => set(rt(x), format!("LW(c, {})", addr(x))),
            0x38 => format!("SW(c, {}, {}); {}", addr(x), r(rt(x)), set(rt(x), "1u".into())),
            0x31 => format!("{} = LW(c, {});", fu(rt(x)), addr(x)),
            0x39 => format!("SW(c, {}, {});", addr(x), fu(rt(x))),
            0x18 | 0x19 | 0x1B | 0x32 | 0x34 | 0x35 | 0x36 | 0x37 | 0x3A | 0x3C | 0x3D | 0x3E | 0x3F => self.vfpu(pc, x),
            _ => { self.bump("desconocidas"); format!("rt_unknown(c, 0x{pc:08X}u, 0x{x:08X}u);") }
        };
        Some(s)
    }

    fn cop1(&mut self, pc: u32, x: u32) -> Option<String> {
        let fmt = rs(x);
        let (ft, fs, fd) = (rt(x), rd(x), sa(x));
        let f = x & 0x3F;
        let s = match fmt {
            0 => set(rt(x), fu(fs)),
            2 => set(rt(x), if fs == 31 { "c->fcr31".into() } else if fs == 0 { "0x00003351u".into() } else { "0u".into() }),
            4 => format!("{} = {};", fu(fs), r(rt(x))),
            6 => if fs == 31 { format!("c->fcr31 = {};", r(rt(x))) } else { "/* ctc1 */".into() },
            8 => return None,
            16 => match f {
                0 => format!("{} = {} + {};", fr(fd), fr(fs), fr(ft)),
                1 => format!("{} = {} - {};", fr(fd), fr(fs), fr(ft)),
                2 => format!("{} = {} * {};", fr(fd), fr(fs), fr(ft)),
                3 => format!("{} = {} / {};", fr(fd), fr(fs), fr(ft)),
                4 => format!("{} = sqrtf({});", fr(fd), fr(fs)),
                5 => format!("{} = fabsf({});", fr(fd), fr(fs)),
                6 => format!("{} = {};", fu(fd), fu(fs)),
                7 => format!("{} = -{};", fr(fd), fr(fs)),
                0x0C => format!("{} = (uint32_t)F2I_ROUND({});", fu(fd), fr(fs)),
                0x0D => format!("{} = (uint32_t)F2I_TRUNC({});", fu(fd), fr(fs)),
                0x0E => format!("{} = (uint32_t)F2I_CEIL({});", fu(fd), fr(fs)),
                0x0F => format!("{} = (uint32_t)F2I_FLOOR({});", fu(fd), fr(fs)),
                0x24 => format!("{} = (uint32_t)F2I_MODE(c, {});", fu(fd), fr(fs)),
                0x30..=0x3F => {
                    let cond = f & 0xF;
                    let (a, b) = (fr(fs), fr(ft));
                    let mut parts = vec![];
                    if cond & 1 != 0 { parts.push(format!("__builtin_isunordered({a}, {b})")); }
                    if cond & 2 != 0 { parts.push(format!("({a} == {b})")); }
                    if cond & 4 != 0 { parts.push(format!("({a} < {b})")); }
                    let e = if parts.is_empty() { "0".to_string() } else { parts.join(" || ") };
                    format!("FCC_SET(c, {e});")
                }
                _ => { self.bump("desconocidas"); format!("rt_unknown(c, 0x{pc:08X}u, 0x{x:08X}u);") }
            },
            20 if f == 0x20 => format!("{} = (float)(int32_t){};", fr(fd), fu(fs)),
            _ => { self.bump("desconocidas"); format!("rt_unknown(c, 0x{pc:08X}u, 0x{x:08X}u);") }
        };
        Some(s)
    }

    fn cond(&self, x: u32) -> (String, bool) {
        let op = x >> 26;
        let (a, b) = (r(rs(x)), r(rt(x)));
        match op {
            4 => (format!("{a} == {b}"), false),
            5 => (format!("{a} != {b}"), false),
            6 => (format!("(int32_t){a} <= 0"), false),
            7 => (format!("(int32_t){a} > 0"), false),
            0x14 => (format!("{a} == {b}"), true),
            0x15 => (format!("{a} != {b}"), true),
            0x16 => (format!("(int32_t){a} <= 0"), true),
            0x17 => (format!("(int32_t){a} > 0"), true),
            1 => {
                let t = rt(x);
                let c = if t & 1 == 0 { format!("(int32_t){a} < 0") } else { format!("(int32_t){a} >= 0") };
                (c, t & 2 != 0)
            }
            0x11 => { let t = rt(x); (if t & 1 == 1 { "FCC(c)".into() } else { "!FCC(c)".into() }, t & 2 != 0) }
            0x12 => { let t = rt(x); let cc = (x >> 18) & 7; let tf = t & 1; (format!("((c->vcr[3] >> {cc}) & 1) == {tf}"), t & 2 != 0) }
            _ => unreachable!(),
        }
    }

    fn goto(&mut self, f: &Func, pc: u32, t: u32) -> String {
        if t >= f.start && t < f.end {
            // Salto hacia atrás = posible bucle: punto de preempción (un load y una rama si no hay nada pendiente).
            if t <= pc { self.bump("puntos de preempción"); return format!("{{ PREEMPT_CHECK(c); goto L_{t:08X}; }}"); }
            return format!("goto L_{t:08X};");
        }
        if let Some(&idx) = self.elf.stub_map.get(&t) { self.bump("saltos de cola a HLE"); return format!("{{ hle_call(c, {idx}); return; }}"); }
        if self.an.starts.contains(&t) || self.an.secondary.contains_key(&t) { self.bump("saltos de cola"); return format!("{{ f_{t:08X}(c); return; }}"); }
        self.bump("ramas fuera de función");
        format!("{{ rt_bad_branch(c, 0x{pc:08X}u, 0x{t:08X}u); return; }}")
    }

    fn call(&mut self, pc: u32, t: u32) -> String {
        if let Some(&idx) = self.elf.stub_map.get(&t) { self.bump("llamadas HLE"); return format!("hle_call(c, {idx});"); }
        if self.an.starts.contains(&t) { return format!("f_{t:08X}(c);"); }
        self.bump("llamadas a destino desconocido");
        format!("rt_bad_branch(c, 0x{pc:08X}u, 0x{t:08X}u);")
    }

    fn delay(&mut self, pc: u32, f: &Func) -> String {
        let d = pc + 4;
        if d >= f.end && !(d < self.an.code_end) { return "/* sin delay slot */".into(); }
        let x = self.word(d);
        match self.simple(d, x) {
            Some(s) => s,
            None => { self.bump("control en delay slot"); format!("rt_unknown(c, 0x{d:08X}u, 0x{x:08X}u); /* control en delay slot */") }
        }
    }

    pub fn function(&mut self, f: &Func, entry: Option<u32>, out: &mut String) {
        // etiquetas
        let mut labels: BTreeSet<u32> = BTreeSet::new();
        let mut a = f.start;
        while a < f.end {
            let x = self.word(a);
            if x >> 26 != 3 {
                if let Some(t) = branch_target(a, x) { if t >= f.start && t < f.end { labels.insert(t); } }
            }
            if let Some(ents) = self.an.jump_tables.get(&a) { for &t in ents { if t >= f.start && t < f.end { labels.insert(t); } } }
            a += 4;
        }
        if let Some(t) = entry { labels.insert(t); }
        let name = entry.unwrap_or(f.start);
        let _ = writeln!(out, "void f_{name:08X}(PspCtx* restrict c) {{\n  FUNC_ENTER(c, 0x{name:08X}u);");
        if self.overrides.contains(&name) {
            self.bump("funciones reemplazadas");
            let _ = writeln!(out, "  ovr_{name:08X}(c);\n}}\n");
            return;
        }
        if let Some(t) = entry { let _ = writeln!(out, "  goto L_{t:08X};"); }
        let mut pc = f.start;
        let mut last_uncond = false;
        self.pfx = Default::default();
        self.pfx_pending = false;
        while pc < f.end {
            if labels.contains(&pc) {
                let _ = writeln!(out, "L_{pc:08X}:;");
                if self.pfx_pending { self.bump("vfpu prefijo cruza etiqueta"); self.pfx = Default::default(); self.pfx_pending = false; }
            }
            let x = self.word(pc);
            self.bump("instrucciones");
            if let Some(s) = self.simple(pc, x) {
                let _ = writeln!(out, "  {s}");
                last_uncond = false;
                pc += 4;
                continue;
            }
            let op = x >> 26;
            let ds = self.delay(pc, f);
            let line: String;
            last_uncond = false;
            match op {
                2 => { let t = branch_target(pc, x).unwrap(); line = format!("{ds} {}", self.goto(f, pc, t)); last_uncond = true; }
                3 => { let t = branch_target(pc, x).unwrap(); line = format!("{ds} c->r[31] = 0x{:08X}u; {}", pc + 8, self.call(pc, t)); }
                0 if x & 0x3F == 8 => {
                    let s = rs(x);
                    last_uncond = true;
                    if s == 31 { line = format!("{ds} return;"); }
                    else if let Some(ents) = self.an.jump_tables.get(&pc).cloned() {
                        self.bump("jr con tabla");
                        let mut sw = format!("{{ uint32_t t = {}; {ds} switch (t) {{", r(s));
                        let uniq: BTreeSet<u32> = ents.into_iter().collect();
                        for t in uniq {
                            if t >= f.start && t < f.end { let _ = write!(sw, " case 0x{t:08X}u: goto L_{t:08X};"); }
                            else if self.an.starts.contains(&t) || self.an.secondary.contains_key(&t) { let _ = write!(sw, " case 0x{t:08X}u: f_{t:08X}(c); return;"); }
                        }
                        let _ = write!(sw, " default: rt_jump_indirect(c, 0x{pc:08X}u, t); return; }} }}");
                        line = sw;
                    } else {
                        self.bump("jr indirecto sin tabla");
                        line = format!("{{ uint32_t t = {}; {ds} rt_jump_indirect(c, 0x{pc:08X}u, t); return; }}", r(s));
                    }
                }
                0 if x & 0x3F == 9 => {
                    self.bump("jalr");
                    line = format!("{{ uint32_t t = {}; {ds} {} rt_call_indirect(c, 0x{pc:08X}u, t); }}", r(rs(x)), set(rd(x), format!("0x{:08X}u", pc + 8)));
                }
                1 if rt(x) & 0x10 != 0 => {
                    // bltzal/bgezal(l)
                    let t = branch_target(pc, x).unwrap();
                    let (cnd, likely) = self.cond(x);
                    if t == pc + 8 { line = format!("{ds} c->r[31] = 0x{:08X}u;", pc + 8); }
                    else if likely { line = format!("if ({cnd}) {{ {ds} c->r[31] = 0x{:08X}u; {} }}", pc + 8, self.call(pc, t)); }
                    else { line = format!("{{ int t = {cnd}; {ds} c->r[31] = 0x{:08X}u; if (t) {{ {} }} }}", pc + 8, self.call(pc, t)); }
                    if rs(x) == 0 && rt(x) & 1 == 1 { /* bal: siempre */ }
                }
                1 | 4..=7 | 0x14..=0x17 | 0x11 | 0x12 => {
                    let t = branch_target(pc, x).unwrap();
                    let (cnd, likely) = self.cond(x);
                    let g = self.goto(f, pc, t);
                    let always = (op == 4 && rs(x) == rt(x)) || (op == 1 && rt(x) == 1 && rs(x) == 0);
                    if always { line = format!("{ds} {g}"); last_uncond = true; }
                    else if likely { line = format!("if ({cnd}) {{ {ds} {g} }}"); }
                    else { line = format!("{{ int t = {cnd}; {ds} if (t) {g} }}"); }
                }
                _ => { line = format!("rt_unknown(c, 0x{pc:08X}u, 0x{x:08X}u);"); }
            }
            let _ = writeln!(out, "  {line}");
            // El delay slot ya se emitió junto a la rama. Si además alguien salta directo a él,
            // se emite una copia alcanzable solo por goto, que después sigue en pc+8.
            pc += 4;
            if pc < f.end && labels.contains(&pc) {
                self.bump("etiquetas en delay slot");
                let _ = writeln!(out, "  if (0) {{ L_{pc:08X}:; {ds} }}");
                last_uncond = false;
            }
            pc += 4;
        }
        if !last_uncond {
            if f.end < self.an.code_end { let _ = writeln!(out, "  f_{:08X}(c); /* caída al final */", f.end); }
            else { let _ = writeln!(out, "  rt_bad_branch(c, 0x{:08X}u, 0x{:08X}u);", f.end, f.end); }
        }
        let _ = writeln!(out, "}}\n");
    }
}

fn mask(size: u32) -> u32 { if size >= 32 { 0xFFFF_FFFF } else { (1u32 << size) - 1 } }
