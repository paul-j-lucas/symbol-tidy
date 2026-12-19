// Exercises tidy_Cursor_isExternalGlobalFunction(): symbol_add() calls it for
// every symbol named "main" to decide whether it's the program's main().  This
// main() has internal linkage, so it isn't the program's main() and, since
// nothing else is, it's reported as unused.

static int main( void ) {
  return 0;
}
