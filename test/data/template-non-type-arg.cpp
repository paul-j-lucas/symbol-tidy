// Exercises cxx_type_template_args_dtor_add_ref(): Buffer<S,4> has a type
// argument (S) and a non-type argument (4), for which libclang has no type.

struct S {
  ~S() { }
};

template<typename T, int N>
struct Buffer {
  T data[N];
};

Buffer<S,4> g;

int main() {
  (void)g.data;
}
