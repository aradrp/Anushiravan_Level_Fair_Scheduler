#include "alfs/scheduler/Scheduler.hpp"

#include "alfs/scheduler/Event.hpp"

#include <algorithm>
#include <climits>
#include <sstream>

namespace alfs::scheduler {

// Linux-like weight table for nice values [-20..19].
// Source: Linux kernel sched/fair.c (prio_to_weight[]).
static const int PRIO_TO_WEIGHT[40] = {
    88761, 71755, 56483, 46273, 36291, 29154, 23254, 18705, 14949, 11916,
    9548,  7620,  6100,  4904,  3906,  3121,  2501,  1991,  1586,  1277,
    1024,  820,   655,   526,   423,   335,   272,   215,   172,   137,
    110,   87,    70,    56,    45,    36,    29,    23,    18,    15};

int Scheduler::nice_to_weight(int nice) {
  if (nice < -20) nice = -20;
  if (nice > 19) nice = 19;
  return PRIO_TO_WEIGHT[nice + 20];
}

Scheduler::Scheduler(int cpuCount, long long quantaUs, bool enableMeta)
    : cpuCount_(cpuCount), quantaUs_(quantaUs), enableMeta_(enableMeta), cgroupRq_(CgroupLess{&cgroups_}) {
  cpus_.resize(static_cast<size_t>(cpuCount_));
  for (int i = 0; i < cpuCount_; i++) {
    cpus_[static_cast<size_t>(i)].id = i;
    cpus_[static_cast<size_t>(i)].runningTaskId = "idle";
  }

  lastSchedule_.assign(static_cast<size_t>(cpuCount_), "idle");

  // Default/root cgroup: id = "0" (no limits).
  Cgroup root;
  root.id = "0";
  root.cpuShares = 1024;
  root.cpuQuotaUs = -1;
  root.cpuPeriodUs = 100000;
  root.cpuMask = utils::mjson::mask_all(cpuCount_);
  root.vruntime = 0;
  cgroups_.emplace(root.id, root);

  // Per-cgroup runqueue for root.
  rqByCgroup_.emplace(root.id, TaskRunQueue(TaskLess{&tasks_}));
}

void Scheduler::ensure_cgroup_exists(const std::string& id) {
  if (cgroups_.find(id) != cgroups_.end()) return;

  Cgroup cg;
  cg.id = id;
  cg.cpuShares = 1024;
  cg.cpuQuotaUs = -1;
  cg.cpuPeriodUs = 100000;
  cg.cpuMask = utils::mjson::mask_all(cpuCount_);

  // New cgroup should not get an unfair head start.
  cg.vruntime = min_cgroup_vruntime();

  cgroups_.emplace(id, cg);
  rqByCgroup_.emplace(id, TaskRunQueue(TaskLess{&tasks_}));
}

void Scheduler::maybe_update_cgroup_membership(const std::string& id) {
  const auto rqIt = rqByCgroup_.find(id);
  const bool hasTasks = (rqIt != rqByCgroup_.end() && !rqIt->second.empty());

  if (hasTasks) {
    cgroupRq_.push(id);
  } else {
    cgroupRq_.remove(id);
  }
}

uint64_t Scheduler::effective_mask(const Task& t) const {
  const uint64_t all = utils::mjson::mask_all(cpuCount_);

  const auto cgIt = cgroups_.find(t.cgroupId);
  const uint64_t cgMask = (cgIt == cgroups_.end()) ? all : (cgIt->second.cpuMask & all);

  return (t.affinityMask & cgMask & all);
}

bool Scheduler::cgroup_eligible_on_cpu(const Cgroup& cg, int cpu) const {
  if (cpu < 0 || cpu >= cpuCount_) return false;
  return (cg.cpuMask & (1ULL << static_cast<unsigned>(cpu))) != 0;
}

bool Scheduler::task_eligible_on_cpu(const Task& t, int cpu) const {
  if (t.state != TaskState::Runnable) return false;
  if (t.burstRemaining > 0) return false;  // handled separately
  if (cpu < 0 || cpu >= cpuCount_) return false;

  const uint64_t mask = effective_mask(t);
  return (mask & (1ULL << static_cast<unsigned>(cpu))) != 0;
}

long long Scheduler::min_task_vruntime_in_cgroup(const std::string& cgId) const {
  // Fast path: heap minimum.
  const auto rqIt = rqByCgroup_.find(cgId);
  if (rqIt != rqByCgroup_.end() && !rqIt->second.empty()) {
    const std::string tid = rqIt->second.peek();
    const auto tIt = tasks_.find(tid);
    if (tIt != tasks_.end()) return tIt->second.vruntime;
  }

  // Fallback: scan.
  long long mn = LLONG_MAX;
  for (const auto& kv : tasks_) {
    const Task& t = kv.second;
    if (t.state == TaskState::Runnable && t.burstRemaining == 0 && t.cgroupId == cgId) {
      mn = std::min(mn, t.vruntime);
    }
  }

  if (mn != LLONG_MAX) return mn;

  // If the cgroup has no runnable tasks, align to the cgroup vruntime.
  const auto cgIt = cgroups_.find(cgId);
  return (cgIt == cgroups_.end()) ? 0LL : cgIt->second.vruntime;
}

long long Scheduler::max_task_vruntime_in_cgroup(const std::string& cgId) const {
  long long mx = LLONG_MIN;
  bool any = false;

  for (const auto& kv : tasks_) {
    const Task& t = kv.second;
    if (t.state == TaskState::Runnable && t.burstRemaining == 0 && t.cgroupId == cgId) {
      mx = any ? std::max(mx, t.vruntime) : t.vruntime;
      any = true;
    }
  }

  if (any) return mx;

  const auto cgIt = cgroups_.find(cgId);
  return (cgIt == cgroups_.end()) ? 0LL : cgIt->second.vruntime;
}

long long Scheduler::min_cgroup_vruntime() const {
  if (!cgroupRq_.empty()) {
    const std::string gid = cgroupRq_.peek();
    const auto it = cgroups_.find(gid);
    if (it != cgroups_.end()) return it->second.vruntime;
  }

  long long mn = LLONG_MAX;
  for (const auto& kv : cgroups_) {
    mn = std::min(mn, kv.second.vruntime);
  }

  return (mn == LLONG_MAX) ? 0LL : mn;
}

void Scheduler::charge_cgroup_runtime(Cgroup& cg) {
  // Enforce quota using incremental accounting *during scheduling*.
  cg.usedUs += quantaUs_;

  const int w = std::max(1, cg.cpuShares);
  const long long delta = (quantaUs_ * 1024LL) / static_cast<long long>(w);
  cg.vruntime += delta;
}

void Scheduler::charge_task_runtime(Task& t) {
  const int w = std::max(1, t.weight);
  const long long delta = (quantaUs_ * 1024LL) / static_cast<long long>(w);
  t.vruntime += delta;
}

void Scheduler::apply_event(const utils::mjson::Value& eobj, std::unordered_set<std::string>& voluntaryStop) {
  using utils::mjson::cpumask_from_json_array;
  using utils::mjson::get_int;
  using utils::mjson::get_string;
  using utils::mjson::get_value;

  if (!eobj.is_object()) return;

  std::string action = normalize_action(get_string(eobj, "action", ""));

  if (action == "TASK_CREATE") {
    const std::string id = get_string(eobj, "taskId", "");
    if (id.empty()) return;
    if (tasks_.find(id) != tasks_.end()) return;

    const int nice = static_cast<int>(get_int(eobj, "nice", 0));

    std::string cgId = get_string(eobj, "cgroupId", "0");
    if (cgId.empty()) cgId = "0";
    ensure_cgroup_exists(cgId);

    Task t;
    t.id = id;
    t.state = TaskState::Runnable;
    t.nice = nice;
    t.weight = nice_to_weight(nice);
    t.cgroupId = cgId;
    t.affinityMask = utils::mjson::mask_all(cpuCount_);

    // Optional affinity/CPU mask at creation (helpful for extra tests).
    if (const auto* cm = get_value(eobj, "cpuMask")) {
      if (cm->is_array()) t.affinityMask = cpumask_from_json_array(*cm, cpuCount_);
    }

    // Start from current minimum to avoid unfair boost.
    t.vruntime = min_task_vruntime_in_cgroup(cgId);

    tasks_.emplace(id, t);

    // Add to cgroup runqueue.
    rqByCgroup_[cgId].push(id);
    maybe_update_cgroup_membership(cgId);

    return;
  }

  if (action == "TASK_EXIT") {
    const std::string id = get_string(eobj, "taskId", "");
    const auto it = tasks_.find(id);
    if (it == tasks_.end()) return;

    voluntaryStop.insert(id);

    Task& t = it->second;
    const std::string cgId = t.cgroupId;

    t.state = TaskState::Exited;
    t.burstRemaining = 0;
    t.burstCpu = -1;

    auto rqIt = rqByCgroup_.find(cgId);
    if (rqIt != rqByCgroup_.end()) rqIt->second.remove(id);
    maybe_update_cgroup_membership(cgId);

    return;
  }

  if (action == "TASK_BLOCK") {
    const std::string id = get_string(eobj, "taskId", "");
    const auto it = tasks_.find(id);
    if (it == tasks_.end()) return;

    voluntaryStop.insert(id);

    Task& t = it->second;
    const std::string cgId = t.cgroupId;

    t.state = TaskState::Blocked;
    // A blocked task is no longer CPU-bursting.
    t.burstRemaining = 0;
    t.burstCpu = -1;

    auto rqIt = rqByCgroup_.find(cgId);
    if (rqIt != rqByCgroup_.end()) rqIt->second.remove(id);
    maybe_update_cgroup_membership(cgId);

    return;
  }

  if (action == "TASK_UNBLOCK") {
    const std::string id = get_string(eobj, "taskId", "");
    const auto it = tasks_.find(id);
    if (it == tasks_.end()) return;

    Task& t = it->second;
    if (t.state == TaskState::Exited) return;

    t.state = TaskState::Runnable;

    // Only non-burst tasks live in the heap.
    if (t.burstRemaining == 0) {
      ensure_cgroup_exists(t.cgroupId);
      rqByCgroup_[t.cgroupId].push(id);
      maybe_update_cgroup_membership(t.cgroupId);
    }

    return;
  }

  if (action == "TASK_YIELD") {
    const std::string id = get_string(eobj, "taskId", "");
    const auto it = tasks_.find(id);
    if (it == tasks_.end()) return;

    voluntaryStop.insert(id);

    Task& t = it->second;
    if (t.state != TaskState::Runnable) return;
    if (t.burstRemaining > 0) return;

    const std::string cgId = t.cgroupId;
    const long long mx = max_task_vruntime_in_cgroup(cgId);
    t.vruntime = mx;  // "go to the back" (project's definition)

    auto rqIt = rqByCgroup_.find(cgId);
    if (rqIt != rqByCgroup_.end()) rqIt->second.fix(id);

    return;
  }

  if (action == "TASK_SETNICE") {
    const std::string id = get_string(eobj, "taskId", "");
    const auto it = tasks_.find(id);
    if (it == tasks_.end()) return;

    Task& t = it->second;
    const int nn = static_cast<int>(get_int(eobj, "newNice", t.nice));
    t.nice = nn;
    t.weight = nice_to_weight(nn);

    // The heap key is vruntime, but keeping fix() here makes the code safe if
    // you later experiment with other policies.
    auto rqIt = rqByCgroup_.find(t.cgroupId);
    if (rqIt != rqByCgroup_.end()) rqIt->second.fix(id);

    return;
  }

  if (action == "TASK_SET_AFFINITY") {
    const std::string id = get_string(eobj, "taskId", "");
    const auto it = tasks_.find(id);
    if (it == tasks_.end()) return;

    const auto* cm = get_value(eobj, "cpuMask");
    if (!cm || !cm->is_array()) return;

    it->second.affinityMask = cpumask_from_json_array(*cm, cpuCount_);
    return;
  }

  if (action == "CGROUP_CREATE") {
    const std::string id = get_string(eobj, "cgroupId", "");
    if (id.empty()) return;

    // If it already exists, treat as modify (keep vruntime/usage).
    ensure_cgroup_exists(id);
    Cgroup& cg = cgroups_[id];

    cg.cpuShares = static_cast<int>(get_int(eobj, "cpuShares", cg.cpuShares));

    if (const auto* q = get_value(eobj, "cpuQuotaUs")) {
      cg.cpuQuotaUs = q->is_number() ? q->num : cg.cpuQuotaUs;
    }

    if (const auto* p = get_value(eobj, "cpuPeriodUs")) {
      cg.cpuPeriodUs = p->is_number() ? p->num : cg.cpuPeriodUs;
    }

    if (const auto* m = get_value(eobj, "cpuMask")) {
      if (m->is_array()) cg.cpuMask = cpumask_from_json_array(*m, cpuCount_);
    }

    return;
  }

  if (action == "CGROUP_MODIFY") {
    const std::string id = get_string(eobj, "cgroupId", "");
    if (id.empty()) return;

    ensure_cgroup_exists(id);
    Cgroup& cg = cgroups_[id];

    // In the official examples, "null" means "no-op".
    if (utils::mjson::has_key(eobj, "cpuShares")) {
      const auto* v = get_value(eobj, "cpuShares");
      if (v && v->is_number()) cg.cpuShares = static_cast<int>(v->num);
    }

    if (utils::mjson::has_key(eobj, "cpuQuotaUs")) {
      const auto* v = get_value(eobj, "cpuQuotaUs");
      if (v && v->is_number()) cg.cpuQuotaUs = v->num;
    }

    if (utils::mjson::has_key(eobj, "cpuPeriodUs")) {
      const auto* v = get_value(eobj, "cpuPeriodUs");
      if (v && v->is_number()) cg.cpuPeriodUs = v->num;
    }

    if (utils::mjson::has_key(eobj, "cpuMask")) {
      const auto* v = get_value(eobj, "cpuMask");
      if (v && v->is_array()) cg.cpuMask = cpumask_from_json_array(*v, cpuCount_);
    }

    return;
  }

  if (action == "CGROUP_DELETE") {
    const std::string id = get_string(eobj, "cgroupId", "");
    if (id.empty()) return;
    if (id == "0") return;  // protect the default group

    const auto cgIt = cgroups_.find(id);
    if (cgIt == cgroups_.end()) return;

    // Move all tasks to root.
    ensure_cgroup_exists("0");

    for (auto& kv : tasks_) {
      Task& t = kv.second;
      if (t.cgroupId != id) continue;

      // Remove from old runqueue.
      if (t.state == TaskState::Runnable && t.burstRemaining == 0) {
        rqByCgroup_[id].remove(t.id);
      }

      t.cgroupId = "0";

      // Align vruntime to not get a free boost in root.
      t.vruntime = std::max(t.vruntime, min_task_vruntime_in_cgroup("0"));

      // Insert into root runqueue if runnable.
      if (t.state == TaskState::Runnable && t.burstRemaining == 0) {
        rqByCgroup_["0"].push(t.id);
      }
    }

    maybe_update_cgroup_membership(id);
    maybe_update_cgroup_membership("0");

    // Remove cgroup from global structures.
    cgroupRq_.remove(id);
    rqByCgroup_.erase(id);
    cgroups_.erase(id);

    return;
  }

  if (action == "TASK_MOVE_CGROUP") {
    const std::string tid = get_string(eobj, "taskId", "");

    // Accept both: newCgroupId (official), cgroupId (common student notes).
    std::string newCg = get_string(eobj, "newCgroupId", "");
    if (newCg.empty()) newCg = get_string(eobj, "cgroupId", "0");
    if (newCg.empty()) newCg = "0";

    const auto it = tasks_.find(tid);
    if (it == tasks_.end()) return;

    Task& t = it->second;
    const std::string oldCg = t.cgroupId;

    ensure_cgroup_exists(newCg);

    if (t.state == TaskState::Runnable && t.burstRemaining == 0) {
      rqByCgroup_[oldCg].remove(tid);
      maybe_update_cgroup_membership(oldCg);

      // Avoid advantage in the new group.
      t.vruntime = std::max(t.vruntime, min_task_vruntime_in_cgroup(newCg));

      t.cgroupId = newCg;
      rqByCgroup_[newCg].push(tid);
      maybe_update_cgroup_membership(newCg);
    } else {
      t.cgroupId = newCg;
    }

    return;
  }

  if (action == "CPU_BURST") {
    const std::string tid = get_string(eobj, "taskId", "");
    const int dur = static_cast<int>(get_int(eobj, "duration", 0));
    const auto it = tasks_.find(tid);
    if (it == tasks_.end()) return;

    Task& t = it->second;
    if (t.state != TaskState::Runnable) return;
    if (dur <= 0) return;

    t.burstRemaining = dur;
    t.burstCpu = -1;

    // Remove from normal runqueue (bursts are scheduled separately).
    rqByCgroup_[t.cgroupId].remove(tid);
    maybe_update_cgroup_membership(t.cgroupId);

    return;
  }

  // Unknown action => ignore.
}

std::string Scheduler::pick_task_for_cpu(int cpu) {
  std::vector<std::string> skippedGroups;
  std::string chosenTask;

  while (!cgroupRq_.empty()) {
    const std::string gid = cgroupRq_.pop_min();

    const auto cgIt = cgroups_.find(gid);
    if (cgIt == cgroups_.end()) {
      continue;
    }

    Cgroup& cg = cgroups_[gid];

    // Skip if this CPU is not allowed.
    if (!cgroup_eligible_on_cpu(cg, cpu)) {
      skippedGroups.push_back(gid);
      continue;
    }

    // Quota: don't schedule if it would exceed quota.
    if (cg.cpuQuotaUs >= 0 && (cg.usedUs + quantaUs_) > cg.cpuQuotaUs) {
      skippedGroups.push_back(gid);
      continue;
    }

    auto rqIt = rqByCgroup_.find(gid);
    if (rqIt == rqByCgroup_.end() || rqIt->second.empty()) {
      // Keep heaps consistent.
      continue;
    }

    TaskRunQueue& rq = rqIt->second;

    std::vector<std::string> skippedTasks;

    while (!rq.empty()) {
      const std::string tid = rq.pop_min();
      const auto tIt = tasks_.find(tid);
      if (tIt == tasks_.end()) continue;

      const Task& t = tIt->second;
      if (!task_eligible_on_cpu(t, cpu)) {
        skippedTasks.push_back(tid);
        continue;
      }

      chosenTask = tid;
      break;
    }

    // Restore skipped tasks back into the cgroup heap.
    for (const auto& tid : skippedTasks) {
      rq.push(tid);
    }

    if (chosenTask.empty()) {
      // This cgroup has runnable tasks, but none can run on this CPU.
      // Keep it for other CPUs.
      skippedGroups.push_back(gid);
      continue;
    }

    // We will run ONE task from this cgroup on this CPU for this tick.
    // Charge it NOW so subsequent CPU selections see the updated numbers.
    charge_cgroup_runtime(cg);

    // If the cgroup still has other runnable tasks, reinsert it into the global heap.
    if (!rq.empty()) cgroupRq_.push(gid);

    break;
  }

  // Put back skipped groups.
  for (const auto& gid : skippedGroups) {
    cgroupRq_.push(gid);
  }

  return chosenTask;
}

Scheduler::TickResult Scheduler::run_tick(long long vtime, const utils::mjson::Value& timeframe) {
  using utils::mjson::get_value;

  // Track which tasks voluntarily stopped (block/exit/yield) to avoid over-counting preemptions.
  std::unordered_set<std::string> voluntaryStop;

  // 1) Apply events of this timeframe.
  if (const auto* evs = get_value(timeframe, "events")) {
    if (evs->is_array()) {
      for (const auto& e : evs->arr) {
        apply_event(e, voluntaryStop);
      }
    }
  }

  // 2) Refresh cgroup periods (for quota enforcement).
  const long long nowUs = vtime * quantaUs_;
  for (auto& kv : cgroups_) {
    kv.second.refresh_period(nowUs);
  }

  TickResult res;
  res.vtime = vtime;
  res.schedule.assign(static_cast<size_t>(cpuCount_), "idle");
  if (enableMeta_) res.meta = TickMeta{};

  std::vector<bool> cpuTaken(static_cast<size_t>(cpuCount_), false);

  struct RunningInfo {
    std::string taskId;
    int cpu = -1;
    bool isBurst = false;
  };

  std::vector<RunningInfo> running;
  running.reserve(static_cast<size_t>(cpuCount_));

  // 3) CPU_BURST tasks first: deterministic, pinned if possible.
  std::vector<std::string> burstIds;
  burstIds.reserve(tasks_.size());
  for (const auto& kv : tasks_) {
    const Task& t = kv.second;
    if (t.state == TaskState::Runnable && t.burstRemaining > 0) burstIds.push_back(kv.first);
  }
  std::sort(burstIds.begin(), burstIds.end());

  auto can_run_burst = [&](const Task& t, int cpu) -> bool {
    if (cpu < 0 || cpu >= cpuCount_) return false;
    if (t.state != TaskState::Runnable) return false;

    const auto cgIt = cgroups_.find(t.cgroupId);
    if (cgIt == cgroups_.end()) return false;

    const Cgroup& cg = cgIt->second;
    if (!cgroup_eligible_on_cpu(cg, cpu)) return false;

    // Quota check (dynamic).
    if (cg.cpuQuotaUs >= 0 && (cg.usedUs + quantaUs_) > cg.cpuQuotaUs) return false;

    const uint64_t mask = effective_mask(t);
    return (mask & (1ULL << static_cast<unsigned>(cpu))) != 0;
  };

  // (a) Honor existing burstCpu.
  for (const auto& tid : burstIds) {
    Task& t = tasks_[tid];
    if (t.burstCpu < 0 || t.burstCpu >= cpuCount_) continue;

    const int cpu = t.burstCpu;
    if (cpuTaken[static_cast<size_t>(cpu)]) {
      t.burstCpu = -1;
      continue;
    }

    if (!can_run_burst(t, cpu)) {
      t.burstCpu = -1;
      continue;
    }

    // Assign.
    res.schedule[static_cast<size_t>(cpu)] = tid;
    cpuTaken[static_cast<size_t>(cpu)] = true;
    running.push_back(RunningInfo{tid, cpu, true});

    // Charge cgroup immediately (quota + group fairness).
    Cgroup& cg = cgroups_[t.cgroupId];
    charge_cgroup_runtime(cg);
    if (cgroupRq_.contains(t.cgroupId)) cgroupRq_.fix(t.cgroupId);
  }

  // (b) Assign unpinned burst tasks.
  for (const auto& tid : burstIds) {
    Task& t = tasks_[tid];
    if (t.burstCpu != -1) continue;

    for (int cpu = 0; cpu < cpuCount_; cpu++) {
      if (cpuTaken[static_cast<size_t>(cpu)]) continue;
      if (!can_run_burst(t, cpu)) continue;

      t.burstCpu = cpu;
      res.schedule[static_cast<size_t>(cpu)] = tid;
      cpuTaken[static_cast<size_t>(cpu)] = true;
      running.push_back(RunningInfo{tid, cpu, true});

      Cgroup& cg = cgroups_[t.cgroupId];
      charge_cgroup_runtime(cg);
      if (cgroupRq_.contains(t.cgroupId)) cgroupRq_.fix(t.cgroupId);
      break;
    }
  }

  // 4) Normal CFS-like selection for remaining CPUs.
  std::vector<std::string> chosenNonBurst;
  chosenNonBurst.reserve(static_cast<size_t>(cpuCount_));

  for (int cpu = 0; cpu < cpuCount_; cpu++) {
    if (cpuTaken[static_cast<size_t>(cpu)]) continue;

    const std::string tid = pick_task_for_cpu(cpu);
    if (tid.empty()) continue;

    res.schedule[static_cast<size_t>(cpu)] = tid;
    cpuTaken[static_cast<size_t>(cpu)] = true;

    chosenNonBurst.push_back(tid);
    running.push_back(RunningInfo{tid, cpu, false});
  }

  // 5) Meta: runnable/blocked lists.
  if (enableMeta_) {
    TickMeta meta;
    meta.preemptions = 0;
    meta.migrations = 0;

    for (const auto& kv : tasks_) {
      const Task& t = kv.second;
      if (t.state == TaskState::Runnable) meta.runnableTasks.push_back(kv.first);
      else if (t.state == TaskState::Blocked) meta.blockedTasks.push_back(kv.first);
    }

    std::sort(meta.runnableTasks.begin(), meta.runnableTasks.end());
    std::sort(meta.blockedTasks.begin(), meta.blockedTasks.end());

    res.meta = std::move(meta);
  }

  // 6) Preemptions & migrations (tick-level).
  std::unordered_map<std::string, int> lastCpuOf;
  std::unordered_map<std::string, int> curCpuOf;

  for (int cpu = 0; cpu < cpuCount_; cpu++) {
    const std::string& id = lastSchedule_[static_cast<size_t>(cpu)];
    if (id != "idle") lastCpuOf[id] = cpu;
  }

  for (int cpu = 0; cpu < cpuCount_; cpu++) {
    const std::string& id = res.schedule[static_cast<size_t>(cpu)];
    if (id != "idle") curCpuOf[id] = cpu;
  }

  int migrations = 0;
  std::unordered_set<std::string> migratedTasks;
  for (const auto& kv : curCpuOf) {
    const auto it = lastCpuOf.find(kv.first);
    if (it != lastCpuOf.end() && it->second != kv.second) {
      migrations++;
      migratedTasks.insert(kv.first);
    }
  }

  int preemptions = 0;
  std::unordered_set<std::string> preemptedTasks;
  for (const auto& kv : lastCpuOf) {
    const std::string& tid = kv.first;
    const auto itT = tasks_.find(tid);
    if (itT == tasks_.end()) continue;

    const Task& t = itT->second;

    // If it blocked/exited/yielded this tick, don't count as preemption.
    if (voluntaryStop.find(tid) != voluntaryStop.end()) continue;

    if (t.state == TaskState::Runnable && curCpuOf.find(tid) == curCpuOf.end()) {
      preemptions++;
      preemptedTasks.insert(tid);
    }
  }

  if (enableMeta_) {
    res.meta->migrations = migrations;
    res.meta->preemptions = preemptions;
  }

  // Update per-task counters.
  for (const auto& tid : migratedTasks) {
    auto it = tasks_.find(tid);
    if (it != tasks_.end()) it->second.counters.migrations++;
  }
  for (const auto& tid : preemptedTasks) {
    auto it = tasks_.find(tid);
    if (it != tasks_.end()) it->second.counters.preemptions++;
  }

  // 7) Accounting updates for tasks.
  //    - Non-burst tasks: update vruntime and reinsert into their cgroup runqueue.
  //    - Burst tasks: decrement burstRemaining if it ran; when it reaches 0, reinsert.

  // Track which cgroups will need membership refresh after reinserting tasks.
  std::unordered_set<std::string> touchedCgroups;

  for (const auto& info : running) {
    auto itT = tasks_.find(info.taskId);
    if (itT == tasks_.end()) continue;

    Task& t = itT->second;
    if (t.state != TaskState::Runnable) continue;

    t.counters.runtimeUsedUs += quantaUs_;

    if (info.isBurst) {
      // Burst tasks do not update vruntime (project hint).
      if (t.burstRemaining > 0) {
        t.burstRemaining--;
        if (t.burstRemaining <= 0) {
          t.burstRemaining = 0;
          t.burstCpu = -1;

          // Back to normal queue.
          rqByCgroup_[t.cgroupId].push(t.id);
          touchedCgroups.insert(t.cgroupId);
        }
      }
      continue;
    }

    // Non-burst: update vruntime.
    charge_task_runtime(t);

    // Put it back into its cgroup runqueue.
    rqByCgroup_[t.cgroupId].push(t.id);
    touchedCgroups.insert(t.cgroupId);
  }

  for (const auto& gid : touchedCgroups) {
    maybe_update_cgroup_membership(gid);
  }

  // 8) Update last schedule.
  lastSchedule_ = res.schedule;

  return res;
}

std::string tick_to_json(const Scheduler::TickResult& t) {
  using utils::mjson::escape_string;

  std::ostringstream oss;
  oss << "{\n";
  oss << "  \"vtime\": " << t.vtime << ",\n";
  oss << "  \"schedule\": [";
  for (std::size_t i = 0; i < t.schedule.size(); i++) {
    if (i) oss << ", ";
    oss << "\"" << escape_string(t.schedule[i]) << "\"";
  }
  oss << "]";

  if (t.meta.has_value()) {
    oss << ",\n";
    oss << "  \"meta\": {\n";
    oss << "    \"preemptions\": " << t.meta->preemptions << ",\n";
    oss << "    \"migrations\": " << t.meta->migrations << ",\n";

    oss << "    \"runnableTasks\": [";
    for (std::size_t i = 0; i < t.meta->runnableTasks.size(); i++) {
      if (i) oss << ", ";
      oss << "\"" << escape_string(t.meta->runnableTasks[i]) << "\"";
    }
    oss << "],\n";

    oss << "    \"blockedTasks\": [";
    for (std::size_t i = 0; i < t.meta->blockedTasks.size(); i++) {
      if (i) oss << ", ";
      oss << "\"" << escape_string(t.meta->blockedTasks[i]) << "\"";
    }
    oss << "]\n";

    oss << "  }";
  }

  oss << "\n}";
  return oss.str();
}

}  // namespace alfs::scheduler
