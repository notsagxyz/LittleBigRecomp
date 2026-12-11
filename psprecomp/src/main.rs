//! psprecomp (PC): uso: psprecomp <EBOOT.elf> <dir_salida>
//! Las direcciones a reemplazar se leen de PSPRECOMP_OVERRIDES o de psprecomp/overrides.txt.
use std::path::Path;

fn main() {
    let args: Vec<String> = std::env::args().collect();
    if args.len() < 3 {
        eprintln!("uso: psprecomp <EBOOT.elf> <dir_salida>");
        std::process::exit(2);
    }
    let ovr_path = std::env::var("PSPRECOMP_OVERRIDES").unwrap_or_else(|_| "psprecomp/overrides.txt".into());
    let ovr = std::fs::read_to_string(&ovr_path).unwrap_or_default();
    if let Err(e) = psprecomp::run(Path::new(&args[1]), Path::new(&args[2]), &ovr, &mut |m| println!("{m}")) {
        eprintln!("{e}");
        std::process::exit(1);
    }
}
