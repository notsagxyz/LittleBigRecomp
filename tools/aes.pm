package aes; # AES-128 en Perl puro (solo descifrado CBC, IV 0). Implementación propia.
use strict; use warnings;
my (@S,@Si);
{ my ($p,$q)=(1,1); my @s=(0)x256;
  do { $p = ($p ^ (($p<<1)&0xFF) ^ (($p&0x80)?0x1B:0)) & 0xFF;
       $q ^= ($q<<1)&0xFF; $q ^= ($q<<2)&0xFF; $q ^= ($q<<4)&0xFF; $q ^= 0x09 if $q & 0x80;
       my $x = $q ^ (($q<<1|$q>>7)&0xFF) ^ (($q<<2|$q>>6)&0xFF) ^ (($q<<3|$q>>5)&0xFF) ^ (($q<<4|$q>>4)&0xFF);
       $s[$p] = ($x ^ 0x63) & 0xFF; } while ($p != 1);
  $s[0]=0x63; @S=@s; $Si[$S[$_]]=$_ for 0..255; }
sub xt { my $a=shift; (($a<<1) ^ (($a&0x80)?0x1B:0)) & 0xFF }
sub mul { my($a,$b)=@_; my $r=0; while($b){ $r^=$a if $b&1; $a=xt($a); $b>>=1 } $r }
my @M9=map{mul($_,9)}0..255; my @M11=map{mul($_,11)}0..255; my @M13=map{mul($_,13)}0..255; my @M14=map{mul($_,14)}0..255;
sub expand { my @k=unpack 'C16',shift; my @w=@k; my $rc=1;
  for (my $i=16;$i<176;$i+=4){ my @t=@w[$i-4..$i-1];
    if($i%16==0){ @t=(@t[1..3],$t[0]); @t=map{$S[$_]}@t; $t[0]^=$rc; $rc=xt($rc) }
    push @w, map{ $w[$i-16+$_]^$t[$_] }0..3 } \@w }
sub dec_block { my($w,$in)=@_; my @s=unpack 'C16',$in;
  $s[$_]^=$w->[160+$_] for 0..15;
  for my $r (reverse 0..9){
    @s=@s[0,13,10,7, 4,1,14,11, 8,5,2,15, 12,9,6,3];   # InvShiftRows
    @s=map{$Si[$_]}@s;
    $s[$_]^=$w->[16*$r+$_] for 0..15;
    if($r){ for my $c(0..3){ my($a,$b,$cc,$d)=@s[4*$c..4*$c+3];
      @s[4*$c..4*$c+3]=($M14[$a]^$M11[$b]^$M13[$cc]^$M9[$d], $M9[$a]^$M14[$b]^$M11[$cc]^$M13[$d],
                        $M13[$a]^$M9[$b]^$M14[$cc]^$M11[$d], $M11[$a]^$M13[$b]^$M9[$cc]^$M14[$d]) } } }
  pack 'C16',@s }
sub cbc_dec { my($key,$data)=@_; my $w=expand($key); my $iv="\0"x16; my $out='';
  for(my $o=0;$o<length $data;$o+=16){ my $b=substr($data,$o,16); $out.=dec_block($w,$b)^$iv; $iv=$b } $out }
1;
