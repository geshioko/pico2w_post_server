# Usage: cmake -DIN=<file> -DOUT=<header> -DNAME=<symbol> -P embed.cmake
# Turns a file into a C byte array so web pages can live as normal .html files.
file(READ "${IN}" hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
file(WRITE "${OUT}"
  "// Generated from ${IN} - do not edit\n"
  "static const char ${NAME}[] = {${bytes}};\n"
  "static const unsigned int ${NAME}_len = sizeof(${NAME});\n")
