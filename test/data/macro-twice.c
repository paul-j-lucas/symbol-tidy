// A variable defined by a macro during the second inclusion of a header: its
// line and column are looked up in the first inclusion, where there's no macro
// expansion.

#define DEFINE_INT(NAME)  int NAME = 0

#include "macro-twice.h"
#define DEFINE_VAR
#include "macro-twice.h"

int main( void ) {
  return x;
}
