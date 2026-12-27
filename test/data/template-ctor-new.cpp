// Exercises scanning a class template for evidence that it constructs its type
// parameter when the evidence is (or isn't) a new-expression.

static void log_call() {
}

// The only evidence that T is constructed is "new T".  The call to log_call()
// is resolved, so it isn't mistaken for a construction.
template<typename T>
struct Maker {
  void make() {
    log_call();
    delete new T;
  }
};

// Here, there's a resolved call, but no evidence that T is constructed.
template<typename T>
struct Viewer {
  static_assert( sizeof(T) > 0 );
  void view() {
    log_call();
  }
};

struct Made {
  Made() { }                            // used: via "new T"
};

struct Viewed {
  Viewed() { }                          // unused: never constructed
};

int main() {
  Maker<Made> m;
  m.make();

  Viewer<Viewed> v;
  v.view();
}
