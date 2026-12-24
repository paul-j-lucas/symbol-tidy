// The range's class is a class template partial specialization having no
// begin() or end() of its own.

template<typename T>
struct S { };

template<typename T>
struct S<T*> : T {
  void f( S &s ) {
    for ( auto x : s )
      (void)x;
  }
};

struct R {
  int* begin() { return nullptr; }
  int* end()   { return nullptr; }
};

int main() {
  S<R*> s;
  s.f( s );
}
