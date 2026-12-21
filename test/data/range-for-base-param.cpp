// A range-for over a derived class calls the non-member begin( base& ) and
// end( base& ) via a derived-to-base conversion, so those functions must not
// be reported as unused.  The functions are static so that nothing else is
// reported.
//
// Exercises the "parameter's class is the range's class or one of its bases"
// check in cxx_find_begin_end_visitor(), including a base that's more than one
// level up.

namespace N {
  struct base { };
  struct derived : base { };

  static int *begin( base& ) { return nullptr; }
  static int *end( base& ) { return nullptr; }
}

int main() {
  N::derived d;
  int sum = 0;
  for ( int i : d )
    sum += i;
  return sum;
}
