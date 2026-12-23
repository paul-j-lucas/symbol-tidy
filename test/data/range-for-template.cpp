// range-for-template.cpp
//
// A range-for in a function template over a parameter whose type depends on a
// template parameter is resolved using the template's actual instantiations:
// only the begin() and end() that the instantiated range types really have
// are referenced.  That includes functions declared after the template but
// before it's instantiated.

struct impl {
  int *begin() { return nullptr; }      // used: sum<impl>(), total<impl>()
  int *end() { return nullptr; }
};

struct unrelated {
  int *begin() { return nullptr; }      // unused: never a range
  int *end() { return nullptr; }
};

struct both {
  int *begin() { return nullptr; }      // unused: the range is const
  int *end() { return nullptr; }
  const int *begin() const { return nullptr; }
  const int *end() const { return nullptr; }
};

template<typename T> struct dep : T { };

template<typename T> static int sum( T &t ) {       // bare template parameter
  int s = 0;
  for ( int i : t )
    s += i;
  return s;
}

template<typename T> static int total( dep<T> &d ) { // dependent base
  int s = 0;
  for ( int i : d )
    s += i;
  return s;
}

// These are declared after the templates above, but before they're used, so
// instantiation finds them.
struct late {
  int *begin() { return nullptr; }      // used: member found at instantiation
  int *end() { return nullptr; }
};

struct nm { };
static int *begin( nm& ) { return nullptr; }    // used: found by ADL
static int *end( nm& ) { return nullptr; }

int main() {
  impl i;
  dep<impl> di;
  late l;
  nm n;
  both const b = both();
  unrelated u;                          // use the class so that only its
  (void)u;                              // unmatched members are reported
  return sum( i ) + total( di ) + sum( l ) + sum( n ) + sum( b );
}
