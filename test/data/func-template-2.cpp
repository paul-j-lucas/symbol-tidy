// References made from inside a function template's body belong to the
// template, so they're reachable only if the template is.

static void g() {
}

template<typename T> static void f( T ) {  // never used
  g();
}

int main() {
}
