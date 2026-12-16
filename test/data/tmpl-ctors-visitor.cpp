struct S {
};

static void helper() {
}

template<typename T>
struct Wrapper {
  void run() {
    helper();                           // resolved call, not a construction
    int *const p = new int;             // "new" of something other than T
    delete p;
  }
};

int main() {
  Wrapper<S> w;
  w.run();
}
