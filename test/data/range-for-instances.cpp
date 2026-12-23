#include <utility>                      // has a dependent call to swap()

// The template's name is that of a dependent call in a standard header, so not
// all of its instantiations are necessarily visible.
template<typename T>
void swap( T &r ) {
  for ( auto x : r )
    (void)x;
}

// Instantiated with an array, which isn't a class.
template<typename T>
void over_array( T &r ) {
  for ( auto x : r )
    (void)x;
}

// Instantiated with an empty pack, so the specialization has no parameter at
// the pack's index.
template<typename... Args>
void over_pack( Args... args ) {
  ([&] {
    for ( auto x : args )
      (void)x;
  }(), ...);
}

int main() {
  int a[] = { 1, 2 };
  swap( a );
  over_array( a );
  over_pack();
}
