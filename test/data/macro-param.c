#define DECLARE(TYPE,VAR,UNUSED)  TYPE VAR = 0

int main() {
  DECLARE(int, x, 42);
  (void)x;
}
