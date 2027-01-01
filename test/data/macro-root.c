#define MAJOR   2
#define VERSION (MAJOR * 100)

#if 1
#elif VERSION >= 200      // not evaluated: no expansion cursor
#endif

int main( void ) {
}
