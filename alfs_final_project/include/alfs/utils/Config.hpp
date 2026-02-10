#pragma once

#include <cstdint>
#include <string>

namespace alfs::utils {

struct Config {
  std::string socketPath = "event.socket";
  int cpuCount = 0;
  long long quantaUs = 0;

  bool enableMeta = true;
};

// Supported CLI forms (for judge compatibility):
//   ./alfs_sched <cpuCount> <quantaUs>
//   ./alfs_sched <socketPath> <cpuCount> <quantaUs>
//
// Optional flags (ignored by judge, useful for local testing):
//   --no-meta
Config parse_config(int argc, char** argv);

void print_usage(const char* argv0);

}  // namespace alfs::utils
