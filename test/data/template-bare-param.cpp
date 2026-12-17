// Exercises cxx_member_add_ref(): in call(), the base of "t.foo()" has the
// type T, a bare template parameter, so the member can't be resolved by name
// because T isn't a class.

struct S {
  void foo() { }
};

template<typename T>
void call( T &t ) {
  t.foo();
}

int main() {
  S s;
  s.foo();
  call( s );
}
