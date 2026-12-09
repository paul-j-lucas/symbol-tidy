static void g() {
  void f();         // block-scope declaration: not visible outside g
}

void f();           // needed by main: not redundant

int main() {
  f();
}

void f() {
}
