// Intentionally has no include guard so that including it twice makes libclang
// report two definitions of DECLARE, hence two attempts to add the same symbol
// for its unused parameter.
#define DECLARE(T,V,INIT)  T V = 0
