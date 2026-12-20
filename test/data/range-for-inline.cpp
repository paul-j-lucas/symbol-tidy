// begin() and end() are in N, but the class is in N::v1, an inline namespace.
// ADL finds them, but the scope walk has to go up from v1 to N.

namespace N {
  inline namespace v1 {
    struct C { };
  }
  static int* begin( C& ) { return nullptr; }
  static int* end( C& )   { return nullptr; }
}

int main() {
  N::C c;
  int sum = 0;
  for ( int i : c )
    sum += i;
  return sum;
}
