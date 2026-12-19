// Test for source_cpp_visit() in source.c.

// Pulls in a header marked as a system header, so source_cpp_visit() visits it
// and its tokens hit the system-header "continue".
#include "source_cpp_visit_sys.h"

#define FOO 1
#define BAR 2
#define BAZ 3

// Conditional with ordinary identifiers and non-identifier tokens ("(", ")"),
// the latter hitting the "continue" for non-identifier tokens inside a
// directive.
#ifdef FOO
#elif defined(BAR) && BAZ
#endif

// The "defined" operator is skipped.
#ifdef FOO
#elif defined(BAR)
#endif

// "__has_include" is skipped.
#ifdef FOO
#elif __has_include("source_cpp_visit_sys.h")
#endif

// A backslash-newline continues the directive onto later lines, so last_line
// is updated.
#ifdef FOO
#elif BAR && \
      BAZ && \
      FOO
#endif

// A plain "#if" is tokenized as a keyword and is scanned for symbols.
#if FOO && \
    BAR
#endif

// "#else" is tokenized as a keyword and is accepted, but it has no symbols.
#ifdef FOO
#else
#endif

// In a skipped block, "#" followed by a literal (the 1) is not an identifier
// or keyword, so the directive is skipped.  "# while" is a keyword that is
// neither "if" nor "else", so the keyword case skips it.  The "0" after "#if"
// is also a non-identifier.
#if 0
# 1 "ignored.c"
# while
#endif

int main( void ) {
  return FOO;
}
