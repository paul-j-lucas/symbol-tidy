static void high_helper( void ) { }
static void low_helper( void ) { }

void lib_version( void ) { }              // Root in both layers.
void high_only( void ) { high_helper(); } // Root only in the high layer.
void low_only( void ) { low_helper(); }   // Root only in the low layer.
void extra_orphan( void ) { }             // Never a root: always unused.
