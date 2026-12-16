struct Base {
  static void* operator new( decltype( sizeof 0 ) n ) {
    return ::operator new( n );
  }

  static void operator delete( void *p ) {
    ::operator delete( p );
  }

  virtual ~Base() {
  }
};

struct Derived : Base {                 // no operator new/delete of its own
};

int main() {
  Derived *const d = new Derived;
  delete d;
}
