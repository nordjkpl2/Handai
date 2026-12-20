#pragma once
// libclang loaded at run time from the backend clang's folder: hn stays one static file and builds without it.
// Signatures come from the vendored third_party/clang-c headers; nothing links against libclang.
#include <clang-c/Index.h>

#include <string>

namespace hn {

#define HN_LIBCLANG_FUNCTIONS(X)                                                                               \
    X(clang_getClangVersion) X(clang_getCString) X(clang_disposeString) X(clang_createIndex)                  \
    X(clang_disposeIndex) X(clang_parseTranslationUnit2FullArgv) X(clang_disposeTranslationUnit)              \
    X(clang_getTranslationUnitCursor) X(clang_visitChildren) X(clang_getCursorKind) X(clang_getCursorSpelling) \
    X(clang_Cursor_isInlineNamespace) X(clang_getInclusions) X(clang_getFileName) X(clang_getNumDiagnostics)  \
    X(clang_getDiagnostic) X(clang_getDiagnosticSeverity) X(clang_formatDiagnostic) X(clang_disposeDiagnostic)

struct LibClang {
#define HN_LIBCLANG_FIELD(f) decltype(&::f) f = nullptr;  // NOLINT(bugprone-macro-parentheses): a field name
    HN_LIBCLANG_FUNCTIONS(HN_LIBCLANG_FIELD)
#undef HN_LIBCLANG_FIELD
    std::string version;  // clang_getClangVersion(): part of the cache key
    std::string driver;   // clang++ beside it, argv[0] of a parse: its folder is where the C++ library is found
};

// Loaded once. Null when libclang is missing or lacks a function above (older than the headers' API):
// C++ then stays opaque, and why() says so for the one warning of the build.
const LibClang* libclang();
const std::string& libclangWhy();

}  // namespace hn
