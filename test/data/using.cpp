// Exercises getConstructorInfo_visitor() for a using declaration in a class:
// one that names a non-constructor member and one that inherits constructors.

struct Base {
  Base() { }
  Base( int ) { }
  void foo() { }
};

struct Derived1 : Base {
  using Base::foo;                      // not a constructor
  void bar() { }
};

struct Derived2 : Base {
  using Base::Base;                     // inheriting constructors
  void baz() { }
};

int main() {
  Derived1 d1;
  d1.foo();
  d1.bar();

  Derived2 d2( 1 );
  d2.baz();
}
