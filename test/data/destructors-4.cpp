// Exercises the recursion guard in cxx_dtor_add_ref().

template<typename T>
struct Ptr {
  T *p_;
  Ptr() : p_( nullptr ) { }
  ~Ptr() { }                            // explicit destructor
};

struct Tree {                           // no explicit destructor
  Ptr<Tree> left, right;
};

int main() {
  Tree t;
}
