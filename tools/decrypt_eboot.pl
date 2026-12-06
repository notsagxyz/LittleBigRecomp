# Descifra un EBOOT ~PSP "tipo 2" (tag D9160BF0) -> ELF. Implementación propia;
# algoritmo según PPSSPP PrxDecrypter (solo referencia). Uso: perl decrypt_eboot.pl EBOOT.BIN keys.txt out.elf
use strict; use warnings; use FindBin; use lib $FindBin::Bin; use aes; use Digest::SHA qw(sha1);
my ($inf,$keyf,$outf)=@ARGV; die "uso: EBOOT keys out\n" unless $outf;
my %K; open my $kf,'<',$keyf or die; while(<$kf>){ next if /^\s*#/; $K{$1}=$2 if /^(\w+)\s*=\s*([0-9A-Fa-f]+)/ }
open my $f,'<:raw',$inf or die; local $/; my $in=<$f>;
die "no es ~PSP\n" unless substr($in,0,4) eq "~PSP";
my $tag=sprintf '%08X',unpack('V',substr($in,0xD0,4)); my $seed=pack 'H*',$K{"tag_$tag"} // die "tag $tag sin clave\n";
my $code=$K{"tag_${tag}_code"}; my $k7=pack 'H*',$K{"kirk7_$code"} // die "falta kirk7_$code\n"; my $k1=pack 'H*',$K{kirk1};
my $decsize=unpack 'V',substr($in,0xB0,4);
die "rango 0xD4 no es cero (no es tipo 2)\n" if substr($in,0xD4,0x58) =~ /[^\0]/;
my $xor = join '', map { my $b=$seed; substr($b,0,1)=chr($_); $b } 0..8;
$xor = aes::cbc_dec($k7,$xor);
# struct PRXType2: tag|empty(0x58)|id(0x10)|sha1(0x14)|kirkHeader(0x40)|kirkMetadata(0x10)|prxHeader(0x80)
my $t = substr($in,0xD0,4) . ("\0"x0x58) . substr($in,0x140,0x10) . substr($in,0x12C,0x14)
      . substr($in,0x80,0x30) . substr($in,0xC0,0x10) . substr($in,0xB0,0x10) . substr($in,0,0x80);
substr($t,0x5C,0x60) = aes::cbc_dec($k7, substr($t,0x5C,0x60));
my ($ttag,$tid,$tsha,$tkh,$tmeta,$tprx)=(substr($t,0,4),substr($t,0x5C,0x10),substr($t,0x6C,0x14),substr($t,0x80,0x40),substr($t,0xC0,0x10),substr($t,0xD0,0x80));
my $h = sha1($ttag . substr($xor,0,0x10) . ("\0"x0x58) . $tid . $tkh . $tmeta . $tprx);
die "SHA1 no coincide (clave o formato incorrecto)\n" unless $h eq $tsha;
print "SHA1 de cabecera OK\n";
# Cabecera KIRK cmd1 (0x90) en offset 0x40
my $hdr = "\0" x 0x90; substr($hdr,0x70,0x10)=$tmeta;
my $kh = aes::cbc_dec($k7, $tkh ^ substr($xor,0x10,0x40)) ^ substr($xor,0x50,0x40);
substr($hdr,0,0x40)=$kh; substr($hdr,0x60,4)=pack 'V',1;
my $buf = $hdr . $tprx . substr($in,0x150);
my ($dsize,$doff)=unpack 'VV',substr($hdr,0x70,8);
printf "cmd1: data_size=0x%X data_offset=0x%X decsize=0x%X\n",$dsize,$doff,$decsize;
my $keys = aes::cbc_dec($k1, substr($hdr,0,0x20)); # AES key + CMAC key (CMAC no se verifica)
my $data = substr($buf,0x90+$doff,$dsize); $dsize -= $dsize % 16; $data=substr($data,0,$dsize);
my $plain = aes::cbc_dec(substr($keys,0,16), $data);
$plain = substr($plain,0,$decsize);
if (substr($plain,0,2) eq "\x1F\x8B") { print "comprimido con gzip, descomprimiendo\n"; require IO::Uncompress::Gunzip; my $o; IO::Uncompress::Gunzip::gunzip(\$plain=>\$o) or die; $plain=$o }
open my $o,'>:raw',$outf or die; print $o $plain; close $o;
printf "escrito %s (%d bytes), magic=%s\n",$outf,length $plain,unpack('H8',$plain);
