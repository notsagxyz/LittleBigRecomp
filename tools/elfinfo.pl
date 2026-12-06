# Analiza el ELF de PSP: segmentos, secciones, module_info, imports/exports (NIDs).
use strict; use warnings; my ($fn,$nidf)=@ARGV; open my $f,'<:raw',$fn or die; local $/; my $d=<$f>;
my %names; if($nidf && open my $nf,'<',$nidf){ local $/="
"; while(<$nf>){ $names{uc $1}{lc $2}=$3 if /^(\w+)\s+0x([0-9a-f]{8})\s+(\S+)/i } }
my ($type,$mach,$ver,$entry,$phoff,$shoff,$flags,$ehs,$phes,$phn,$shes,$shn,$shstr)=unpack 'x16 v v V V V V V v v v v v v',$d;
printf "ELF type=0x%04X entry=0x%08X flags=0x%08X phnum=%d shnum=%d\n",$type,$entry,$flags,$phn,$shn;
my @ph; for my $i(0..$phn-1){ my @p=unpack 'V8',substr($d,$phoff+$i*$phes,32); push @ph,\@p;
  printf " PH%d type=0x%X off=0x%06X vaddr=0x%08X paddr=0x%08X filesz=0x%06X memsz=0x%06X flags=%d\n",$i,@p[0..6] }
sub v2o{ my $v=shift; for(@ph){ next unless $_->[0]==1; return $v-$_->[2]+$_->[1] if $v>=$_->[2] && $v<$_->[2]+$_->[4] } undef }
my @sh; my $sstr; for my $i(0..$shn-1){ push @sh,[unpack 'V10',substr($d,$shoff+$i*$shes,40)] }
$sstr=$sh[$shstr][4] if @sh;
for(@sh){ my $n=unpack 'Z*',substr($d,$sstr+$_->[0]); printf " SH %-22s type=%-2d addr=0x%08X off=0x%06X size=0x%06X\n",$n,$_->[1],$_->[3],$_->[4],$_->[5] if $n }
# module_info = paddr del primer PH (convención PSP)
my $mio = $ph[0][3] & 0x7FFFFFFF; my $mi=substr($d,$mio,52);
my ($attr,$mv,$mname,$gp,$et,$ee,$st,$se)=unpack 'v v Z28 V V V V V',$mi;
printf "module_info en 0x%X: name=%s attr=0x%X ver=0x%X gp=0x%08X ent=0x%08X-0x%08X stub=0x%08X-0x%08X\n",$mio,$mname,$attr,$mv,$gp,$et,$ee,$st,$se;
my $total=0; my $o=v2o($st);
while($o < v2o($se)){ my ($np,$ver,$fl,$esz,$vc,$fc,$nids,$funcs)=unpack 'V v v C C v V V',substr($d,$o,20);
  my $lib = $np ? unpack('Z*',substr($d,v2o($np),64)) : '?'; printf "\nIMPORT %s (ver 0x%X flags 0x%X) funcs=%d vars=%d\n",$lib,$ver,$fl,$fc,$vc;
  for my $i(0..$fc-1){ my $nid=unpack 'V',substr($d,v2o($nids)+4*$i,4); my $h=sprintf '%08x',$nid;
    printf "  0x%s  stub=0x%08X  %s\n",$h,$funcs+8*$i,$names{uc $lib}{$h}//$names{ANY}{$h}//"?" } $total+=$fc; $o+=$esz*4 }
print "\nTOTAL funciones importadas: $total\n";
