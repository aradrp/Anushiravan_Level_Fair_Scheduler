#include "alfs/scheduler/Cgroup.hpp"

namespace alfs::scheduler {

void Cgroup::refresh_period(long long nowUs) {
  const long long period = (cpuPeriodUs <= 0) ? 100000 : cpuPeriodUs;
  const long long idx = nowUs / period;
  if (idx != periodIndex) {
    periodIndex = idx;
    usedUs = 0;
  }
}

bool Cgroup::throttled() const {
  if (cpuQuotaUs < 0) return false;
  return usedUs >= cpuQuotaUs;
}

}  // namespace alfs::scheduler
