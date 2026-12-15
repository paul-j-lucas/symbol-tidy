#include "redundant-1.h"
#include "redundant-2.h"

int main() {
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
