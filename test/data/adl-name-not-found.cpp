// A function that could be found by argument-dependent lookup by its parameter
// type, but whose name no standard header calls.

#include <utility>                      // has dependent calls, e.g., to swap()

struct S {
};

static void describe( S const& ) {
}

int main() {
  std::pair<S,int> p{};                 // S is used as a template argument
  describe( p.first );
}
