file(READ "${infile}" bytes HEX)
string(REGEX REPLACE "(..)" "0x\\1," code "${bytes}")
file(WRITE "${outfile}" "constexpr unsigned char kernel[]={${code}};")
