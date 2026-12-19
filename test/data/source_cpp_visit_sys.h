// Everything after the pragma is considered to be in a system header, so
// every token below hits the "continue" at line 202.
#pragma GCC system_header

#if defined(FOO)
#endif

int sys_var;
