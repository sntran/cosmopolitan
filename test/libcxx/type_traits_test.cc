#include <type_traits>

template <typename T>
int first(const std::remove_extent_t<T> *p) {
  return *p;
}

template <typename T>
int second(const std::remove_all_extents_t<T> *p) {
  return p[1];
}

int main() {
  int a[2] = {1, 2};
  if (first<int[2]>(a) != 1)
    return 1;
  if (second<int[1][2]>(a) != 2)
    return 2;
  return 0;
}
