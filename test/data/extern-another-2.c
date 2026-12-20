// Tests symbol_is_unneeded_ext_link "referenced from another file."

extern int shared( void );

int other( void ) {
  return shared();
}
