#pragma once

#include <string>

namespace alfs::scheduler {

struct CPU {
  int id = 0;
  std::string runningTaskId = "idle";
};

}  // namespace alfs::scheduler
