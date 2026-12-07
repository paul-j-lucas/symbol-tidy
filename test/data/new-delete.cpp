#include <new>

struct singleton {
  void* operator new( std::size_t )           { return &_instance; }
  void  operator delete( void*, std::size_t ) { /* do nothing */ }

  static singleton _instance;
};

singleton singleton::_instance;

int main() {
  singleton *p = new singleton;
  // ...
  delete p;
}
