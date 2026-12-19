// Exercises tidy_Cursor_inLinkageSpec(): the forward declaration of N::f() is
// inside a namespace, so the search for an enclosing linkage specification has
// to continue upward from the namespace.

namespace N {
  static void f();
}

int main() {
  N::f();
}

namespace N {
  static void f() {
  }
}
