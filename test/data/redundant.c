#include "redundant-1.h"
#include "redundant-2.h"

static void block_scope_func() {
  void redundant_dec_1();
}

// Redeclaration produced by a macro expansion.
#define DECLARE_FN(NAME)          void NAME()

DECLARE_FN( redundant_dec_2 );

int main() {
  block_scope_func();
  inline_func();
  redundant_dec_1();
  redundant_dec_2();
  redundant_dec_3();
}

void redundant_dec_1() {
}

void redundant_dec_2() {
}

void redundant_dec_3() {
  for (;;) ;
}

extern inline void inline_func();
