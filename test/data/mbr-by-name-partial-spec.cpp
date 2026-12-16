template<typename T>
struct Base {
  void foo() { }
};

template<typename T>
struct Holder {
  void foo() { }
};

template<typename T>
struct Holder<T*> : Base<T> {           // partial specialization
  Holder<T*> *self_;                    // current instantiation
  void run() { self_->foo(); }          // dependent: foo is in dependent base
};

int main() {
  Holder<int*> h;
  h.run();
}
