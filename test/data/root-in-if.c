// Symbols referenced only in a plain #if must be marked as roots, i.e., not
// reported as unused.  "if" is tokenized as CXToken_Keyword, not
// CXToken_Identifier, so it used to be skipped by source_cpp_visit().

// Referenced only in a plain #if: must NOT be reported.
#define ONLY_IN_IF            1

// Referenced only in the second line of a continued plain #if: must NOT be
// reported.
#define ONLY_IN_IF_CONTINUED  2

// Referenced only as the operand of "defined" in a plain #if: must NOT be
// reported.
#define ONLY_IN_IF_DEFINED    3

// Referenced only in #elif (always worked): must NOT be reported.
#define ONLY_IN_ELIF          4

// Referenced only in #ifdef (always worked): must NOT be reported.
#define ONLY_IN_IFDEF         5

// Never referenced: MUST be reported (control).
#define TRULY_UNUSED          6

#if ONLY_IN_IF
#endif

#if 1 && \
    ONLY_IN_IF_CONTINUED
#endif

#if defined( ONLY_IN_IF_DEFINED )
#endif

#ifdef ONLY_IN_IFDEF
#elif ONLY_IN_ELIF
#endif

int main( void ) {
  return 0;
}
