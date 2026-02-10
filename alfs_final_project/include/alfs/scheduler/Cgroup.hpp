#pragma once

#include <cstdint>
#include <string>

namespace alfs::scheduler {

struct Cgroup {
  std::string id;

  // Shares act like a "weight" at the group level (hierarchical fairness).
  int cpuShares = 1024;

  // Quota/period are expressed in microseconds. cpuQuotaUs = -1 means "no quota".
  long long cpuQuotaUs = -1;
  long long cpuPeriodUs = 100000;

  // CPU mask restricts where tasks in this cgroup can run.
  uint64_t cpuMask = ~0ULL;

  // Accounting for quota enforcement
  long long periodIndex = 0;
  long long usedUs = 0;

  // Group-level vruntime for hierarchical scheduling.
  long long vruntime = 0;

  void refresh_period(long long nowUs);
  bool throttled() const;
};

}  // namespace alfs::scheduler
