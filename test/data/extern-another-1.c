// Tests symbol_is_unneeded_ext_link "referenced from another file."

extern int other( void );

// Defined and called here, and also called from b.c, so it must stay external.
int shared( void ) {
  return 1;
}

int main( void ) {
  return shared() + other();
}
