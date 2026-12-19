// Exercises tidy_Cursor_isExternalGlobalFunction(): symbol_add() calls it for
// every symbol named "main" to decide whether it's the program's main().  The
// tag below is named "main" but isn't a function at all.

struct main {                           // a tag named main: not a function
  int x;
};

int main( void ) {
  struct main m = { 0 };
  return m.x;
}
