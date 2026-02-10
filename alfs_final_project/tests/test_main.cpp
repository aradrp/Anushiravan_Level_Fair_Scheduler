#include <iostream>

int run_runqueue_tests();
int run_scheduler_basic_tests();

int main() {
  int rc = 0;
  rc |= run_runqueue_tests();
  rc |= run_scheduler_basic_tests();
  if (rc == 0) {
    std::cout << "All tests passed ✅\n";
  }
  return rc;
}
