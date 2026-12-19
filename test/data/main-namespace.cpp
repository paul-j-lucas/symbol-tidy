// Exercises tidy_Cursor_isExternalGlobalFunction(): symbol_add() calls it for
// every symbol named "main" to decide whether it's the program's main().  The
// scoped name of a function in an anonymous namespace omits the namespace, so
// the overload of main() below is also named "main" but isn't the program's.

namespace {
  int main( int ) {
    return 0;
  }
}

int main() {
  return main( 1 );
}
