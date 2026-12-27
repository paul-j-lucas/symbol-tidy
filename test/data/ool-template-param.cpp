// Exercises mapping template parameters of out-of-line member definitions of
// class templates back to those of the primary template.

// A concept's template parameter is an "orphan" (its semantic parent isn't a
// template cursor), but there's no out-of-line member, so there's nothing to
// map it to.
template<typename V>
concept Sized = sizeof(V) > 0;

template<typename T>
struct S {
  T    get();
  void local();
};

// Here, R appears only before the member's name (return type and qualifier), so
// it isn't mapped.
template<typename R>
R S<R>::get() {
  return {};
}

// Here, X appears after the member's name, so it's mapped back to T.
template<typename X>
void S<X>::local() {
  X x{};
  (void)x;
}

// M is used only by the out-of-line definition, so it's used only if the mapping
// works.
template<typename M>
struct OnlyOol {
  unsigned f();
};

template<typename N>
unsigned OnlyOol<N>::f() {
  return sizeof(N);
}

// For a member of a nested class template, both A2 and B2 are orphans, but the
// member's class has only one parameter, so there's nothing at B2's position.
template<typename A>
struct Outer {
  static_assert( sizeof(A) > 0 );
  template<typename B>
  struct Inner {
    static_assert( sizeof(B) > 0 );
    unsigned f();
  };
};

template<typename A2>
template<typename B2>
unsigned Outer<A2>::Inner<B2>::f() {
  return sizeof(B2);
}

int main() {
  S<int> s;
  s.local();

  OnlyOol<int> o;
  Outer<int>::Inner<char> i;

  static_assert( Sized<int> );

  return s.get() + o.f() + i.f();
}
