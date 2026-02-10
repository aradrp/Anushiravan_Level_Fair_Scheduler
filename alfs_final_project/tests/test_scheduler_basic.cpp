#include "alfs/scheduler/Scheduler.hpp"

#include <cassert>
#include <iostream>

using alfs::scheduler::Scheduler;
using alfs::utils::mjson::parse;

int run_scheduler_basic_tests() {
  std::cout << "[test] Scheduler basic...\n";

  Scheduler sch(1, 1000, true);

  auto t0 = parse(R"({"vtime":0,"events":[{"action":"TASK_CREATE","taskId":"T1","nice":0},{"action":"TASK_CREATE","taskId":"T2","nice":0}]})");
  auto r0 = sch.run_tick(0, t0);
  assert(r0.schedule.size() == 1);
  assert(r0.schedule[0] == "T1");

  auto t1 = parse(R"({"vtime":1,"events":[]})");
  auto r1 = sch.run_tick(1, t1);
  assert(r1.schedule[0] == "T2");

  auto t2 = parse(R"({"vtime":2,"events":[]})");
  auto r2 = sch.run_tick(2, t2);
  // should alternate again
  assert(r2.schedule[0] == "T1");

  // yield should push task to back (max vruntime), so the other task should run
  auto t3 = parse(R"({"vtime":3,"events":[{"action":"TASK_YIELD","taskId":"T1"}]})");
  auto r3 = sch.run_tick(3, t3);
  assert(r3.schedule[0] == "T2");

  std::cout << "[test] Scheduler basic OK\n";
  return 0;
}
