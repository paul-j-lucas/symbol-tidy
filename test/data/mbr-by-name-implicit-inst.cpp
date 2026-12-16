template<typename T> struct Pool {
  void add() { }
};

template<typename T> struct Widget {
  Pool<int> pool_;                      // concrete implicit instantiation
  void run() { pool_.Pool<T>::add(); }  // dependent qualifier on concrete base
};

int main() {
  Widget<int> w;
  w.run();
}
