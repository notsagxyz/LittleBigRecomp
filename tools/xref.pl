# Referencias a direcciones de datos (patrón lui+imm) y llamadores de funciones. Uso: xref.pl elf addr...
use strict; use warnings; my ($fn,@t)=@ARGV; open my $f,'<:raw',$fn or die; my $d=do{local $/;<$f>};
my ($tbase,$toff,$tsize)=(0x08804030,0x1030,0x3A24F8); my $n=$tsize/4; my @w=unpack "V$n",substr($d,$toff,$tsize);
my %want=map{(hex($_)=>[])}@t; my %calls=map{(hex($_)=>[])}@t;
sub s16{ my $v=shift; $v>=0x8000?$v-0x10000:$v }
for my $k(0..$#w){ my $x=$w[$k]; my $op=$x>>26; my $pc=$tbase+4*$k;
  if($op==3){ my $tg=(($pc+4)&0xF0000000)|(($x&0x3FFFFFF)<<2); push @{$calls{$tg}},$pc if $calls{$tg} }
  next unless $op==0x0F; my $r=($x>>16)&31; my $hi=($x&0xFFFF)<<16;
  for my $j($k+1..($k+24>$#w?$#w:$k+24)){ my $y=$w[$j]; my $o=$y>>26; my $rs=($y>>21)&31; my $rt=($y>>16)&31;
    if($rs==$r && ($o==0x09||($o>=0x20&&$o<=0x2E)||$o==0x31||$o==0x39||$o==0x32||$o==0x3A||$o==0x36||$o==0x3E)){ my $a=($hi+s16($y&0xFFFF))&0xFFFFFFFF;
      push @{$want{$a}},sprintf('0x%08X',$tbase+4*$j) if $want{$a} }
    last if ($o==0x0F && $rt==$r) || (($o==0x09||$o==0x0D||($o>=0x20&&$o<=0x26)) && $rt==$r && $rs!=$r) }
}
for(@t){ my $a=hex $_; printf "%s: datos refs=%d [%s]  llamadas=%d [%s]\n",$_,scalar @{$want{$a}},join(' ',@{$want{$a}}[0..(@{$want{$a}}>12?11:$#{$want{$a}})]),scalar @{$calls{$a}},join(' ',map{sprintf '0x%08X',$_}@{$calls{$a}}[0..(@{$calls{$a}}>12?11:$#{$calls{$a}})]) }
