// Exercises non-member begin()/end() overload preference and ADL through base
// classes.  The functions are static, or the classes are in an unnamed
// namespace, so that the only warnings are the expected ones.

// Overload preference: a range-for over derived calls begin( derived& ), not
// begin( base& ), even though begin( base& ) is declared first.
namespace prefer {
  struct base { };
  struct derived : base { };

  static int *begin( base& ) { return nullptr; }        // unused
  static int *end( base& ) { return nullptr; }          // unused
  static int *begin( derived& ) { return nullptr; }
  static int *end( derived& ) { return nullptr; }
}

// Friends defined in the base class are found for a derived range.
namespace {
  namespace friends {
    struct base {
      friend int *begin( base& ) { return nullptr; }
      friend int *end( base& ) { return nullptr; }
    };
    struct derived : base { };
  }
}

// begin()/end() are in the base class's namespace, not the derived class's.
namespace A {
  struct base { };
  static int *begin( base& ) { return nullptr; }
  static int *end( base& ) { return nullptr; }
}
namespace B {
  struct derived : A::base { };
}

int main() {
  int sum = 0;

  prefer::derived d1;
  for ( int i : d1 )
    sum += i;

  friends::derived d2;
  for ( int i : d2 )
    sum += i;

  B::derived d3;
  for ( int i : d3 )
    sum += i;

  return sum;
}
