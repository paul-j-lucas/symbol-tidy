// Exercises cxx_tmpl_param_visitor(): the class argument is the template's
// second parameter, so the visitor has to step past the first parameter.

struct S {
  S() { }
};

template<typename T, typename U>
struct Pair {
  T first;
  U second;
};

Pair<int,S> g;

int main() {
  (void)g.first;
  (void)g.second;
}
