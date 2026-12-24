// An override of a virtual function declared in a system header, in a class
// that's excluded but whose function isn't.  Requires the configuration to
// ignore "Excluded" completely, but only for override-excluded-class.h.

#include "exclude-class.hpp"
#include <exception>

struct Excluded : std::exception {
  char const* what() const noexcept override {
    return "";
  }
  void never_called() { }
};

int main() {
}
