// range-for-template-fallback.cpp
//
// When a dependent range-for can't be resolved from the template's
// instantiations, every begin() and end() with the signature of one that a
// range-for could call is conservatively referenced.  That happens when:
//
//  + The range isn't a parameter of the function template.
//  + The template is also called by another template, so not every
//    instantiation is visible.
//
// Functions that can't possibly match are still reported as unused.

struct from_local {
  int *begin() { return nullptr; }      // used: conservative fallback
  int *end() { return nullptr; }
};

struct from_outer {
  int *begin() { return nullptr; }      // used: conservative fallback
  int *end() { return nullptr; }
};

struct extra {
  int *begin() { return nullptr; }      // used: matches, though never a range
  int *end() { return nullptr; }
};

struct wrong_args {
  int *begin( int ) { return nullptr; } // unused: has an argument
  int *end( int ) { return nullptr; }
};

// The range is a local variable, not a parameter.
template<typename T> static int with_local( T &t ) {
  T copy = t;
  int s = 0;
  for ( int i : copy )
    s += i;
  return s;
}

// inner() is also called by outer(), a template, so the instantiations of
// inner() can't all be seen.
template<typename T> static int inner( T &t ) {
  int s = 0;
  for ( int i : t )
    s += i;
  return s;
}

template<typename T> static int outer( T &t ) {
  return inner( t );
}

int main() {
  from_local fl;
  from_outer fo;
  extra e;
  wrong_args wa;
  (void)e;
  (void)wa;
  return with_local( fl ) + outer( fo );
}
