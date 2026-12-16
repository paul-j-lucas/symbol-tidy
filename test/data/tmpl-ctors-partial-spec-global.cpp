struct S {
  S() { }
};

template<typename T, typename U>
struct Pair {
};

template<typename T>
struct Pair<T,int> {                    // partial specialization
  T first;
};

Pair<S,int> g;

int main() {
  (void)g.first;
}
