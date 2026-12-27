struct A {
  ~A() { }
};

template<typename>
struct B {
  A a;
};

int main() {
  B<int> b;
  (void)b;
}
