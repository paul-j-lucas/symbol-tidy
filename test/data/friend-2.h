/**
 * Test derived from SWISH++.
 *
 * Copyright (C) 1998-2026 Paul J. Lucas
 *
 * @sa https://github.com/paul-j-lucas/swishxx
 */

#ifndef swishxx_token_hpp
#define swishxx_token_hpp

class token_stream;

class token {
  friend token_stream& operator>>( token_stream&, token& );
};

class token_stream {
};

token_stream& operator>>( token_stream &ts, token& );

#endif /* swishxx_token_hpp */
