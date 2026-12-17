// Exercises cxx_find_begin_end_visitor(): Range has no begin() or end() member
// functions, so the search falls back to non-member begin(T&) and end(T&).
// Both the members of Range and the declarations in the enclosing scope
// include candidates that must be rejected.
//
// Everything is defined, after main(), so every forward declaration is needed
// and there should be no output.

struct Other {
};

struct Range {
  void add( int ) { }                   // member with an argument
  int size() const { return 0; }        // constness doesn't match non-const
};

void note( int );                       // 1 parameter, not a reference

int* begin( Range const& );             // constness doesn't match non-const
int* end( Range const& );
int* begin( Other& );                   // reference, but to a different class
int* begin( Range& );                   // non-const parameter
int* end( Range& );

int main() {
  Range r;
  r.add( 1 );
  (void)r.size();
  note( 2 );
  Other o;
  (void)begin( o );

  for ( int i : r )                     // non-const range
    (void)i;

  Range const &cr = r;
  for ( int i : cr )                    // const range
    (void)i;
}

void note( int ) { }

int* begin( Range const& ) { return nullptr; }
int* end( Range const& ) { return nullptr; }
int* begin( Other& ) { return nullptr; }
int* begin( Range& ) { return nullptr; }
int* end( Range& ) { return nullptr; }
