// A non-member begin() taking a reference to a non-class type.
static void begin( int& ) {
}

int main() {
  int i = 0;
  begin( i );
}
