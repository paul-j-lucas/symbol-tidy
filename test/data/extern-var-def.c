// Exercises tidy_isCursorDefinition(): an extern variable declaration without
// an initializer isn't a definition.  The variable is static first so that it
// keeps internal linkage and is defined exactly once, by the first declaration.

static int declared;                    // tentative definition
extern int declared;                    // not a definition: no initializer

int main( void ) {
  return declared;
}
