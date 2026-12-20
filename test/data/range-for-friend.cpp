// Exercises the scope walk in visit_CXXForRangeStmt() when begin() and end()
// aren't found in the class or in any enclosing scope.  The friend functions
// are defined inside the class, so their lexical parent is the class, not the
// namespace; clang_visitChildren() of the namespace and of the translation
// unit therefore never sees them.

namespace N {
  namespace {
    struct friendly {
      friend int *begin( friendly& ) { return nullptr; }
      friend int *end( friendly& ) { return nullptr; }
    };
  }
}

int main() {
  N::friendly f;
  int sum = 0;
  for ( int i : f )
    sum += i;
  return sum;
}
