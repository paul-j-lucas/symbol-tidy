// A member function template of an unnamed class can't be added as a symbol.
struct {
  template<typename T>
  void g( T t ) {
    for ( auto x : t )
      (void)x;
  }
} unnamed;

int main() {
  (void)unnamed;
}
