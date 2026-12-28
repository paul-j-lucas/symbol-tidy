#include "macro-twice-2.h"
#include "macro-twice-2.h"              // identical redefinition is legal

int main() {
  DECLARE( int, x, 42 );
  (void)x;
}
