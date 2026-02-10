#include "alfs/scheduler/RunQueue.hpp"

#include <cassert>
#include <iostream>
#include <unordered_map>

using alfs::scheduler::Cgroup;
using alfs::scheduler::CgroupRunQueue;
using alfs::scheduler::Task;
using alfs::scheduler::TaskRunQueue;
using alfs::scheduler::TaskState;

int run_runqueue_tests() {
  std::cout << "[test] RunQueue...\n";

  std::unordered_map<std::string, Task> tasks;
  tasks.emplace("A", Task{"A", TaskState::Runnable, 0, 1024, 30, ~0ull, "0"});
  tasks.emplace("B", Task{"B", TaskState::Runnable, 0, 1024, 10, ~0ull, "0"});
  tasks.emplace("C", Task{"C", TaskState::Runnable, 0, 1024, 20, ~0ull, "0"});

  TaskRunQueue rq(alfs::scheduler::TaskLess{&tasks});
  rq.push("A");
  rq.push("B");
  rq.push("C");

  assert(rq.peek_min() == "B");
  assert(rq.pop_min() == "B");
  assert(rq.peek_min() == "C");

  // remove arbitrary
  rq.remove("A");
  assert(!rq.contains("A"));
  assert(rq.peek_min() == "C");

  // update key + fix
  tasks["C"].vruntime = 5;
  rq.fix("C");
  assert(rq.peek_min() == "C");

  // group heap
  std::unordered_map<std::string, Cgroup> cgroups;
  Cgroup g1; g1.id = "g1"; g1.vruntime = 50;
  Cgroup g2; g2.id = "g2"; g2.vruntime = 10;
  cgroups.emplace("g1", g1);
  cgroups.emplace("g2", g2);

  CgroupRunQueue grq(alfs::scheduler::CgroupLess{&cgroups});
  grq.push("g1");
  grq.push("g2");
  assert(grq.peek_min() == "g2");

  std::cout << "[test] RunQueue OK\n";
  return 0;
}
