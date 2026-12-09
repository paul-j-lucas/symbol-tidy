/**
 * Test derived from SWISH++.
 *
 * Copyright (C) 1998-2026 Paul J. Lucas
 *
 * @sa https://github.com/paul-j-lucas/swishxx
 */

#include "friend-2.h"

int main() {
  token_stream ts;
  token t;
  ts >> t;

  (void)t;
}

token_stream& operator>>( token_stream &ts, token& ) {
  return ts;
}
