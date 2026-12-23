// The range is an "unexposed" expression having a child.  That child (the
// condition) isn't a DeclRefExpr.
template<typename T>
void unexposed_expr( T t ) {
  for ( auto x : __builtin_choose_expr( 1, t, t ) )
    (void)x;
}

// The range is a parenthesized expression.
template<typename T>
void paren_expr( T t ) {
  for ( auto x : (t) )
    (void)x;
}

// The range is a local variable, not a parameter.
template<typename T>
void local_var( T t ) {
  T u = t;
  for ( auto x : u )
    (void)x;
}

// The parameter's function is a member function, not a function template.
template<typename T>
struct S {
  void f( T t ) {
    for ( auto x : t )
      (void)x;
  }
};

int main() {
}
