use strict; use FindBin; use lib $FindBin::Bin; use aes;
# FIPS-197 C.1: key 000102..0f, plaintext 00112233..ff -> ct 69c4e0d86a7b0430d8cdb78070b4c55a
my $p = aes::cbc_dec(pack('H*','000102030405060708090a0b0c0d0e0f'), pack('H*','69c4e0d86a7b0430d8cdb78070b4c55a'));
print unpack('H*',$p) eq '00112233445566778899aabbccddeeff' ? "AES OK\n" : "AES FAIL ".unpack('H*',$p)."\n";
