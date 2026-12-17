// Exercises cxx_member_def_ctor_add_ref(): S has a user-declared default
// constructor and no other constructors, so using one of its non-static members
// implies S::S() was called even though no S object is constructed here.

struct S {
  S() { }
  int x;
  void m() { }
};

void use( S *p ) {
  p->x = 1;
  p->m();
}

int main() {
  use( nullptr );
}
