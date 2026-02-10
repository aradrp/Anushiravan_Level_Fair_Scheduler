#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "alfs/scheduler/Cgroup.hpp"
#include "alfs/scheduler/CPU.hpp"
#include "alfs/scheduler/RunQueue.hpp"
#include "alfs/scheduler/Task.hpp"
#include "alfs/utils/Json.hpp"

namespace alfs::scheduler {

// A CFS-style scheduler with:
// - per-task vruntime (fairness between tasks)
// - per-cgroup vruntime + cpuShares (hierarchical fairness)
// - cpuQuota/cpuPeriod throttling
// - CPU masks (task affinity & cgroup cpuMask)
// - a heap-based runqueue with O(log n) remove/update
class Scheduler {
 public:
  struct TickMeta {
    int preemptions = 0;
    int migrations = 0;
    std::vector<std::string> runnableTasks;
    std::vector<std::string> blockedTasks;
  };

  struct TickResult {
    long long vtime = 0;
    std::vector<std::string> schedule;
    std::optional<TickMeta> meta;
  };

  Scheduler(int cpuCount, long long quantaUs, bool enableMeta);

  TickResult run_tick(long long vtime, const utils::mjson::Value& timeframe);

 private:
  int cpuCount_ = 0;
  long long quantaUs_ = 0;
  bool enableMeta_ = true;

  std::unordered_map<std::string, Task> tasks_;
  std::unordered_map<std::string, Cgroup> cgroups_;

  // One runqueue per cgroup (stores task IDs).
  std::unordered_map<std::string, TaskRunQueue> rqByCgroup_;

  // Global runqueue of runnable cgroups (stores cgroup IDs).
  CgroupRunQueue cgroupRq_;

  std::vector<CPU> cpus_;
  std::vector<std::string> lastSchedule_;

  // --- helpers ---
  static int nice_to_weight(int nice);

  void ensure_cgroup_exists(const std::string& id);
  void maybe_update_cgroup_membership(const std::string& id);

  uint64_t effective_mask(const Task& t) const;
  bool task_eligible_on_cpu(const Task& t, int cpu) const;
  bool cgroup_eligible_on_cpu(const Cgroup& cg, int cpu) const;

  long long min_task_vruntime_in_cgroup(const std::string& cgId) const;
  long long max_task_vruntime_in_cgroup(const std::string& cgId) const;
  long long min_cgroup_vruntime() const;

  void apply_event(const utils::mjson::Value& eobj, std::unordered_set<std::string>& voluntaryStop);

  // Picks a single non-burst task for a CPU (removes it from its cgroup runqueue).
  // Returns empty string if nothing runnable.
  std::string pick_task_for_cpu(int cpu);

  // Accounting updates.
  void charge_cgroup_runtime(Cgroup& cg);
  void charge_task_runtime(Task& t);
};

// Converts a tick result to the expected JSON output.
std::string tick_to_json(const Scheduler::TickResult& t);

}  // namespace alfs::scheduler
