# Escaneo rápido del .text: clases de instrucciones, llamadores de imports, constantes de tiempo.
use strict; use warnings; my ($fn,$info)=@ARGV; open my $f,'<:raw',$fn or die; my $d=do{local $/;<$f>};
my ($tbase,$toff,$tsize)=(0x08804030,0x1030,0x3A24F8); my $n=$tsize/4; my @w=unpack "V$n",substr($d,$toff,$tsize);
my %stub; open my $i,'<',$info or die; while(<$i>){ $stub{hex $2}=$3 if /^\s+0x(\w+)\s+stub=0x(\w+)\s+(\S+)/ }
my %cls; my %callers; my %funcs; my (@lui);
for my $k(0..$#w){ my $x=$w[$k]; my $op=$x>>26; my $pc=$tbase+4*$k;
  my $c = $op==0x11?'FPU': ($op==0x18||$op==0x19||$op==0x1B||$op==0x34||$op==0x37||$op==0x3C||$op==0x3F)?'VFPU-alu':
          ($op==0x32||$op==0x36||$op==0x3A||$op==0x3E||$op==0x35||$op==0x3D)?'VFPU-ldst':($op==0x12)?'VFPU-cop2(mfv/mtv/bvf)':
          ($op==3)?'jal':($op==0&&($x&0x3F)==9)?'jalr':($op==0&&($x&0x3F)==8)?'jr':'otro';
  $cls{$c}++;
  if($op==3){ my $t=(($pc+4)&0xF0000000)|(($x&0x3FFFFFF)<<2); $funcs{$t}++; push @{$callers{$stub{$t}}},$pc if $stub{$t} }
  if($op==0x0F){ my $imm=$x&0xFFFF; push @lui,[$pc,$imm,$k] }
}
print "Instrucciones en .text: $n\n"; printf "  %-24s %8d (%.2f%%)\n",$_,$cls{$_},100*$cls{$_}/$n for sort{$cls{$b}<=>$cls{$a}}keys %cls;
printf "Destinos distintos de jal (funciones directas): %d\n", scalar grep { $_>=$tbase && $_<$tbase+$tsize } keys %funcs;
print "\nLlamadores de funciones de tiempo/frame:\n";
for my $s(qw(sceDisplayWaitVblankStart sceDisplayGetVcount sceDisplaySetFrameBuf sceKernelGetSystemTimeWide sceKernelGetSystemTimeLow sceKernelGetSystemTime sceRtcGetCurrentClock sceKernelLibcClock sceKernelLibcGettimeofday sceKernelLibcTime sceKernelDelayThread sceKernelDelayThreadCB sceGeDrawSync sceGeListSync sceCtrlReadBufferPositive sceAudioOutputBlocking sceAudioOutputPannedBlocking sceAudioOutput2OutputBlocking __sceSasCore __sceSasCoreWithMix sceKernelSysClock2USecWide sceKernelSysClock2USec)){
  my $c=$callers{$s}||[]; printf "  %-32s %3d llamadas: %s\n",$s,scalar @$c, join ' ',map{sprintf '0x%08X',$_}@$c[0..($#$c>7?7:$#$c)] }
# constantes float relacionadas con 30/60 Hz cargadas con lui (+ori)
my %fc=(0x3D08=>'1/30 (0x3D088889)',0x3C88=>'1/60 (0x3C888889)',0x41F0=>'30.0',0x4270=>'60.0',0x4170=>'15.0',0x4120=>'10.0',0x3F00=>'0.5');
print "\nCargas de constantes float con lui (upper16):\n";
for my $u(sort keys %fc){ my @h=grep{$_->[1]==$u}@lui; printf "  %-20s %4d sitios  %s\n",$fc{$u},scalar @h, join ' ',map{sprintf '0x%08X',$_->[0]}@h[0..($#h>5?5:$#h)] }
# en .rodata/.data: palabras exactas
my %exact=(0x3D088889=>'1/30',0x3C888889=>'1/60',0x41F00000=>'30.0f',0x42700000=>'60.0f',0x3FA9_9999_9999_999A=>'');
for my $sec([0x08BA7AE0,0x3A4AE0,0x2D2B8,'.rodata'],[0x08BD4DC0,0x3D1DC0,0xA2CC,'.data']){ my($b,$o,$s,$nm)=@$sec; my @v=unpack 'V'.($s>>2),substr($d,$o,$s);
  for my $c(0x3D088889,0x3C888889,0x41F00000,0x42700000){ my @h=grep{$v[$_]==$c}0..$#v; printf "  %s: 0x%08X x%d %s\n",$nm,$c,scalar @h,join ' ',map{sprintf '0x%08X',$b+4*$_}@h[0..($#h>5?5:$#h)] } }
