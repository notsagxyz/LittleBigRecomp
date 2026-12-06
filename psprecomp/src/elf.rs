//! Carga del ELF de PSP (ET_EXEC con base fija): secciones, imagen de memoria e imports.

use std::collections::BTreeMap;

pub struct Section {
    pub name: String,
    pub addr: u32,
    pub size: u32,
    pub kind: u32,
}

pub struct Import {
    pub lib: String,
    pub nid: u32,
    pub stub: u32,
}

pub struct Elf {
    pub entry: u32,
    pub base: u32,
    /// Imagen de memoria del segmento PT_LOAD (filesz; el resto es BSS).
    pub image: Vec<u8>,
    pub mem_size: u32,
    pub sections: Vec<Section>,
    pub gp: u32,
    pub imports: Vec<Import>,
    pub stub_map: BTreeMap<u32, usize>,
}

fn u16le(d: &[u8], o: usize) -> u16 { u16::from_le_bytes([d[o], d[o + 1]]) }
fn u32le(d: &[u8], o: usize) -> u32 { u32::from_le_bytes([d[o], d[o + 1], d[o + 2], d[o + 3]]) }

impl Elf {
    pub fn parse(d: &[u8]) -> Result<Elf, String> {
        if d.len() < 52 || &d[0..4] != b"\x7FELF" { return Err("no es un ELF".into()); }
        if u16le(d, 0x10) != 2 { return Err("se esperaba ET_EXEC (base fija)".into()); }
        let entry = u32le(d, 0x18);
        let phoff = u32le(d, 0x1C) as usize;
        let shoff = u32le(d, 0x20) as usize;
        let phentsize = u16le(d, 0x2A) as usize;
        let phnum = u16le(d, 0x2C) as usize;
        let shentsize = u16le(d, 0x2E) as usize;
        let shnum = u16le(d, 0x30) as usize;
        let shstrndx = u16le(d, 0x32) as usize;
        if phnum != 1 { return Err(format!("se esperaba 1 PT_LOAD, hay {phnum}")); }
        let p = phoff;
        let (off, vaddr, paddr, filesz, memsz) =
            (u32le(d, p + 4) as usize, u32le(d, p + 8), u32le(d, p + 12), u32le(d, p + 16) as usize, u32le(d, p + 20));
        let _ = phentsize;
        let image = d[off..off + filesz].to_vec();

        let mut sections = Vec::new();
        if shnum > 0 {
            let strtab = u32le(d, shoff + shstrndx * shentsize + 16) as usize;
            for i in 0..shnum {
                let s = shoff + i * shentsize;
                let name_off = u32le(d, s) as usize;
                let mut e = strtab + name_off;
                while d[e] != 0 { e += 1; }
                let name = String::from_utf8_lossy(&d[strtab + name_off..e]).to_string();
                if name.is_empty() { continue; }
                sections.push(Section { name, kind: u32le(d, s + 4), addr: u32le(d, s + 12), size: u32le(d, s + 20) });
            }
        }

        let mut elf = Elf { entry, base: vaddr, image, mem_size: memsz, sections, gp: 0, imports: vec![], stub_map: BTreeMap::new() };

        // module_info: el paddr del primer segmento es su offset en el archivo (convención PSP).
        let mi = (paddr & 0x7FFF_FFFF) as usize;
        let mi_addr = vaddr + (mi - off) as u32;
        elf.gp = elf.r32(mi_addr + 32);
        let stub_top = elf.r32(mi_addr + 44);
        let stub_end = elf.r32(mi_addr + 48);
        let mut a = stub_top;
        while a < stub_end {
            let name_p = elf.r32(a);
            let esz = elf.r8(a + 8) as u32;
            let nfunc = elf.r16(a + 10) as u32;
            let nids = elf.r32(a + 12);
            let funcs = elf.r32(a + 16);
            let lib = if name_p != 0 { elf.cstr(name_p) } else { "?".into() };
            for i in 0..nfunc {
                let imp = Import { lib: lib.clone(), nid: elf.r32(nids + 4 * i), stub: funcs + 8 * i };
                elf.stub_map.insert(imp.stub, elf.imports.len());
                elf.imports.push(imp);
            }
            if esz == 0 { break; }
            a += esz * 4;
        }
        Ok(elf)
    }

    pub fn in_image(&self, a: u32) -> bool { a >= self.base && a + 4 <= self.base + self.image.len() as u32 }
    pub fn r8(&self, a: u32) -> u8 { self.image[(a - self.base) as usize] }
    pub fn r16(&self, a: u32) -> u16 { u16le(&self.image, (a - self.base) as usize) }
    pub fn r32(&self, a: u32) -> u32 { u32le(&self.image, (a - self.base) as usize) }
    pub fn cstr(&self, a: u32) -> String {
        let mut s = Vec::new();
        let mut p = a;
        while self.in_image(p) && self.r8(p) != 0 && s.len() < 256 { s.push(self.r8(p)); p += 1; }
        String::from_utf8_lossy(&s).to_string()
    }
    pub fn section(&self, name: &str) -> Option<&Section> { self.sections.iter().find(|s| s.name == name) }
}
