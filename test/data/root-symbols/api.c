#include "api.h"

static void open_helper( void ) { }
static void close_helper( void ) { }

void api_open( void ) { open_helper(); }
void api_close( void ) { close_helper(); }
