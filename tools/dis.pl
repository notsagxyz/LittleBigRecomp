# Desensamblador MIPS/Allegrex mínimo (solo para análisis). Uso: dis.pl elf info desde hasta
use strict; use warnings; my ($fn,$info,$from,$to)=@ARGV; open my $f,'<:raw',$fn or die; my $d=do{local $/;<$f>};
my %stub; if(open my $i,'<',$info){ while(<$i>){ $stub{hex $2}=$3 if /^\s+0x(\w+)\s+stub=0x(\w+)\s+(\S+)/ } }
my @R=qw(zr at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp fp ra);
sub rd32{ unpack 'V',substr($d,$_[0]-0x08804000+0x1000,4) }
sub s16{ my $v=shift; $v>=0x8000?$v-0x10000:$v }
my %I=(0x08=>'addi',0x09=>'addiu',0x0A=>'slti',0x0B=>'sltiu',0x0C=>'andi',0x0D=>'ori',0x0E=>'xori',0x20=>'lb',0x21=>'lh',0x23=>'lw',0x24=>'lbu',0x25=>'lhu',0x28=>'sb',0x29=>'sh',0x2B=>'sw',0x31=>'lwc1',0x39=>'swc1',0x22=>'lwl',0x26=>'lwr',0x2A=>'swl',0x2E=>'swr',0x32=>'lv.s',0x36=>'lv.q',0x3A=>'sv.s',0x3E=>'sv.q');
my %F=(0x00=>'sll',0x02=>'srl',0x03=>'sra',0x04=>'sllv',0x06=>'srlv',0x07=>'srav',0x08=>'jr',0x09=>'jalr',0x0A=>'movz',0x0B=>'movn',0x0C=>'syscall',0x10=>'mfhi',0x12=>'mflo',0x18=>'mult',0x19=>'multu',0x1A=>'div',0x1B=>'divu',0x20=>'add',0x21=>'addu',0x22=>'sub',0x23=>'subu',0x24=>'and',0x25=>'or',0x26=>'xor',0x27=>'nor',0x2A=>'slt',0x2B=>'sltu',0x2C=>'max',0x2D=>'min');
my %B=(0x04=>'beq',0x05=>'bne',0x06=>'blez',0x07=>'bgtz',0x14=>'beql',0x15=>'bnel',0x16=>'blezl',0x17=>'bgtzl');
my %FP=(0=>'add.s',1=>'sub.s',2=>'mul.s',3=>'div.s',4=>'sqrt.s',5=>'abs.s',6=>'mov.s',7=>'neg.s',0x24=>'cvt.w.s',0x0D=>'trunc.w.s');
for(my $pc=hex $from;$pc<hex $to;$pc+=4){ my $x=rd32($pc); my $op=$x>>26; my($rs,$rt,$rd,$sa,$fu)=(($x>>21)&31,($x>>16)&31,($x>>11)&31,($x>>6)&31,$x&63); my $imm=$x&0xFFFF; my $s;
  if($x==0){$s='nop'}
  elsif($op==0){ my $m=$F{$fu}//sprintf('special_%02x',$fu);
    $s = $fu<=3 ? "$m $R[$rd], $R[$rt], $sa" : $fu==8 ? "jr $R[$rs]" : $fu==9 ? "jalr $R[$rd], $R[$rs]" : $fu>=0x10&&$fu<=0x12 ? "$m $R[$rd]" : $fu>=0x18&&$fu<=0x1B ? "$m $R[$rs], $R[$rt]" : "$m $R[$rd], $R[$rs], $R[$rt]" }
  elsif($op==3||$op==2){ my $t=(($pc+4)&0xF0000000)|(($x&0x3FFFFFF)<<2); $s=sprintf "%s 0x%08X%s",$op==3?'jal':'j',$t,$stub{$t}?"  <$stub{$t}>":'' }
  elsif($B{$op}){ $s=sprintf "%s %s, %s, 0x%08X",$B{$op},$R[$rs],$R[$rt],$pc+4+4*s16($imm) }
  elsif($op==1){ $s=sprintf "%s %s, 0x%08X",(qw(bltz bgez bltzl bgezl))[$rt&3]//"regimm$rt",$R[$rs],$pc+4+4*s16($imm) }
  elsif($op==0x0F){ $s=sprintf "lui %s, 0x%04X",$R[$rt],$imm }
  elsif($I{$op}){ my $m=$I{$op}; my $ft=($op==0x31||$op==0x39)?"f$rt":$R[$rt];
    $s = $op>=0x20 ? sprintf("%s %s, %d(%s)",$m,$ft,s16($imm),$R[$rs]) : sprintf("%s %s, %s, %s",$m,$R[$rt],$R[$rs],($op>=0x0C&&$op<=0x0E)?sprintf('0x%X',$imm):s16($imm)) }
  elsif($op==0x11){ my $fmt=$rs; if($fmt==0){$s="mfc1 $R[$rt], f$rd"}elsif($fmt==4){$s="mtc1 $R[$rt], f$rd"}elsif($fmt==8){$s=sprintf "bc1%s 0x%08X",($rt&1)?'t':'f',$pc+4+4*s16($imm)}
    elsif($fmt==16){ $s=sprintf "%s f%d, f%d, f%d",$FP{$fu}//($fu>=0x30?'c.cond.s':"fpu_$fu"),$sa,$rd,$rt } elsif($fmt==20){$s="cvt.s.w f$sa, f$rd"} else {$s=sprintf "cop1 0x%08X",$x} }
  else { $s=sprintf ".word 0x%08X (op %02x)",$x,$op }
  printf "%08X: %08X  %s\n",$pc,$x,$s }
