// Exercises visit_CXXForRangeStmt() for:
//  + A non-class range (early return).
//  + A class whose begin() and end() are both inherited.
//  + A class that overrides begin() but inherits end() (name hiding).

namespace N {
  struct base {
    int *begin() { return nullptr; }
    int *end() { return nullptr; }
  };

  // begin() and end() are inherited, so they aren't children of derived.
  struct derived : base {
  };

  struct base2 {
    int *begin() { return nullptr; }    // hidden by derived2::begin()
    int *end() { return nullptr; }
  };

  // derived2::begin() hides base2::begin(); end() is still inherited.
  struct derived2 : base2 {
    int *begin() { return nullptr; }
  };
}

int main() {
  int sum = 0;

  // Range is an array, not a class: clang_getTypeDeclaration() isn't a class
  // declaration.
  int a[] = { 1, 2, 3 };
  for ( int i : a )
    sum += i;

  // Both begin() and end() come from the base class.
  N::derived d;
  for ( int i : d )
    sum += i;

  // begin() comes from the derived class, end() from the base class.
  N::derived2 d2;
  for ( int i : d2 )
    sum += i;

  return sum;
}
