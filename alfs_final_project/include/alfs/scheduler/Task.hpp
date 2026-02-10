#pragma once

#include <cstdint>
#include <string>

namespace alfs::scheduler {

enum class TaskState { Runnable, Blocked, Exited };

struct TaskCounters {
  long long runtimeUsedUs = 0;
  int preemptions = 0;
  int migrations = 0;
};

struct Task {
  std::string id;

  TaskState state = TaskState::Runnable;

  // CFS parameters
  int nice = 0;
  int weight = 1024;
  long long vruntime = 0;

  // CPU affinity: bitmask of allowed CPUs.
  // We keep it 64-bit since the project constraints usually keep cpuCount small.
  uint64_t affinityMask = ~0ULL;

  // Cgroup membership
  std::string cgroupId = "0";

  // CPU_BURST support (duration in ticks)
  int burstRemaining = 0;
  int burstCpu = -1;

  TaskCounters counters;
};

}  // namespace alfs::scheduler
