// Exercises the "continue" in macro_get_params() for a token in a macro's
// parameter list that is neither an identifier nor punctuation.

// A keyword used as a macro parameter name: the preprocessor treats it as an
// ordinary identifier, but libclang reports it as CXToken_Keyword.
#define KEYWORD_PARAM(int,y)    ((int) + (y))

// A comment inside the parameter list: clang_tokenize() retains comments as
// CXToken_Comment tokens.
#define COMMENT_PARAM(a /* first */, b /* second */)  ((a) * (b))

int main( void ) {
  return KEYWORD_PARAM( 1, 2 ) + COMMENT_PARAM( 3, 4 );
}
