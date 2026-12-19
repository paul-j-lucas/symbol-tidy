// Exercises the "default:" case in tidy_Cursor_hasAnyAttr(): f is declared via
// a typedef of a function type, so the type of its cursor isn't a function type
// even though f is a function.

typedef void fn_t( void );

static fn_t f;                          // declared using the typedef
static void g( void );                  // ordinary declaration

int main( void ) {
  f();
  g();
}

static void f( void ) {
}

static void g( void ) {
}
