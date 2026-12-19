# Writes OUT: every file of the lib folder LIB (FILES) as bytes inside hn, so the compiler is one file.
set(body "")
set(table "")
set(i 0)
foreach(file IN LISTS FILES)
  file(RELATIVE_PATH name "${LIB}" "${file}")
  file(READ "${file}" hex HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
  string(APPEND body "static const unsigned char f${i}[] = {${bytes}0};\n")
  string(APPEND table "    {\"${name}\", f${i}, sizeof f${i} - 1},\n")
  math(EXPR i "${i} + 1")
endforeach()
file(WRITE "${OUT}" "// generated from lib/ - do not edit
#include \"module/lib_files.hpp\"

namespace hn {

${body}
const LibFile libFiles[] = {
${table}};
const std::size_t libFileCount = ${i};

}  // namespace hn
")
