#!/usr/bin/perl
# Histograma de instrucciones VFPU en .text. Uso: vfpu_hist.pl EBOOT.elf
use strict;
open my $f, '<:raw', $ARGV[0] or die; local $/; my $d = <$f>;
my $off = 0x1030; my $size = 0x3A24F8 + 0x24 + 0x1C;
my %h;
for (my $p = 0x1000; $p < 0x1000 + 0x3A2544; $p += 4) {
  my $x = unpack('V', substr($d, $p, 4)); my $op = $x >> 26; my $k;
  if ($op == 0x12) { my $rs = ($x >> 21) & 31; next unless $rs == 3 || $rs == 7 || $rs == 8; $k = sprintf("cop2 rs=%d%s", $rs, $rs==8?"":(($x>>7)&1?" (vc)":"")); }
  elsif ($op == 0x18 || $op == 0x19 || $op == 0x1B) { $k = sprintf("op%02X sub%d", $op, ($x >> 23) & 7); }
  elsif ($op == 0x34) { my $s = ($x >> 24) & 3; $k = sprintf("op34 s%d f%02X r%02X", $s, ($x >> 16) & 0x1F, ($x>>21)&7) ; $k = sprintf("op34 s%d sub%d", $s, ($x>>21)&7) if $s != 0; }
  elsif ($op == 0x37) { $k = sprintf("op37 sub%d", ($x >> 23) & 7); }
  elsif ($op == 0x3C) { $k = sprintf("op3C sub%d f%02X", ($x >> 23) & 7, ($x >> 16) & 0x1F); }
  elsif ($op == 0x3F) { $k = sprintf("op3F %08X", $x & 0xFFFF0000); }
  elsif ($op == 0x32 || $op == 0x35 || $op == 0x36 || $op == 0x3A || $op == 0x3D || $op == 0x3E) { $k = sprintf("ldst %02X%s", $op, ($op==0x35||$op==0x3D)?(($x>>1)&1?" r":" l"):""); }
  else { next }
  $h{$k}++;
}
printf "%7d %s\n", $h{$_}, $_ for sort { $h{$b} <=> $h{$a} } keys %h;
