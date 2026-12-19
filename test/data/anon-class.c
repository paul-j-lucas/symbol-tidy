// Exercises tidy_Cursor_inAnonymousClass(): the members of an anonymous union
// and of an unnamed struct are inside an anonymous class, so symbol_add()
// skips them and they're never reported as unused.

struct S {
  int used;
  union {                               // anonymous union
    int a;
    float b;
  };
  struct {                              // unnamed struct type
    int c;
  } inner;
};

static struct S s;

int main( void ) {
  s.used = 0;
  (void)s.inner;
}
