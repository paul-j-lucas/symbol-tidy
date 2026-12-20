// Exercises the "used, but referenced indirectly" return in
// symbol_is_unneeded_ext_link().

int f() {
  // operator() is made a root, which marks F used, which marks f() used.
  struct F {
    int operator()() const { return 1; }
  };
  return 0;
}

int main() {
  // f() is never called, so nothing ever references it.
  return 0;
}
