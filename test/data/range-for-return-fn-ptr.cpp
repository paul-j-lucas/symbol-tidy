// A function template returning a function pointer: the returned type's
// parameters must not be counted when getting a parameter's index.

struct R {
  int* begin() { return nullptr; }
  int* end()   { return nullptr; }
};

// The range is deliberately not the first parameter.
template<typename T>
void (*f( int, T t ))( int ) {
  for ( auto x : t )
    (void)x;
  return nullptr;
}

int main() {
  f( 0, R{} );
}
