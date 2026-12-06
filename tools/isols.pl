use strict; use warnings;
my ($iso,$out,@want)=@ARGV; open(my $f,"<:raw",$iso) or die "no ISO"; 
sub rd{my($lba,$len)=@_;seek $f,$lba*2048,0;read $f,my $b,$len;$b}
my $pvd=rd(16,2048); my $root=substr($pvd,156,34);
my %files;
sub walk{my($lba,$size,$path)=@_; my $d=rd($lba,$size); my $o=0;
 while($o<length $d){my $l=ord substr($d,$o,1); if(!$l){$o=(int($o/2048)+1)*2048;next}
  my $ext=unpack('V',substr($d,$o+2,4)); my $sz=unpack('V',substr($d,$o+10,4)); my $fl=ord substr($d,$o+25,1);
  my $nl=ord substr($d,$o+32,1); my $n=substr($d,$o+33,$nl); $o+=$l;
  next if $n eq "\0"||$n eq "\1"; $n=~s/;1$//; my $p="$path/$n";
  if($fl&2){walk($ext,$sz,$p)}else{$files{$p}=[$ext,$sz]}}}
walk(unpack('V',substr($root,2,4)),unpack('V',substr($root,10,4)),'');
for(sort keys %files){printf "%10d %8d %s\n",$files{$_}[1],$files{$_}[0],$_ if !@want || $ENV{LIST}}
for my $w(@want){my $e=$files{$w} or die "no $w"; open my $o,'>:raw',"$out/".(split '/',$w)[-1]; print $o rd($e->[0],$e->[1]); }
