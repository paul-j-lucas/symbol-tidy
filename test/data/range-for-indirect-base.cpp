// The non-member begin() and end() take a base of a base of the range's class.

struct B0 { };
struct B1 : B0 { };
struct D  : B1 { };

static int* begin( B0& ) { return nullptr; }
static int* end( B0& )   { return nullptr; }

int main() {
  D d;
  for ( int x : d )
    (void)x;
}
