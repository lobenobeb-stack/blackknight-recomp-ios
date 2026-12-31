#include "../runtime/platform/ios/fiber.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace bkr;
static Fiber g_main, g_worker;
static int g_log[8];
static int g_n = 0;
static void Worker(void* arg) {
  int* counter = (int*)arg;
  for (int i = 0; i < 3; i++) {
    g_log[g_n++] = 100 + i;
    (*counter)++;
    FiberSwitch(g_worker, g_main);  // yield back
  }
  g_log[g_n++] = 999;
  FiberSwitch(g_worker, g_main);    // final yield; never returns
}
int main() {
  std::vector<uint8_t> stack(256 * 1024);
  int counter = 0;
  FiberInit(g_worker, stack.data(), stack.size(), Worker, &counter);
  for (int i = 0; i < 4; i++) {
    g_log[g_n++] = i;
    FiberSwitch(g_main, g_worker);
  }
  assert(counter == 3);
  const int expect[] = {0, 100, 1, 101, 2, 102, 3, 999};
  assert(g_n == 8);
  for (int i = 0; i < 8; i++) assert(g_log[i] == expect[i]);
  puts("test_fiber OK");
  return 0;
}
