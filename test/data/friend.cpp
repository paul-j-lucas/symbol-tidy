class S {
  friend void f();
};

void f();

int main() {
  f();
}

void f() {
}
