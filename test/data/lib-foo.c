// A "library": there is no main(), so nothing is a root unless configured.

static void helper( void ) {
}

void init( void ) {
  helper();                             // Used only if init() is a root.
}

void cleanup( void ) {
}

void orphan( void ) {                   // Never a root: always unused.
}
