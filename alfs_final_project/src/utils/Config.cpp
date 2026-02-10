#include "alfs/utils/Config.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace alfs::utils {

static bool is_flag(const std::string& s) { return !s.empty() && s[0] == '-'; }

Config parse_config(int argc, char** argv) {
  Config cfg;

  std::vector<std::string> positional;
  positional.reserve(static_cast<size_t>(argc));

  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    if (a == "--no-meta") {
      cfg.enableMeta = false;
      continue;
    }
    if (is_flag(a)) {
      // Unknown flag: ignore to stay compatible with future runners.
      continue;
    }
    positional.push_back(a);
  }

  if (positional.size() == 2) {
    cfg.cpuCount = std::stoi(positional[0]);
    cfg.quantaUs = std::stoll(positional[1]);
  } else if (positional.size() == 3) {
    cfg.socketPath = positional[0];
    cfg.cpuCount = std::stoi(positional[1]);
    cfg.quantaUs = std::stoll(positional[2]);
  } else {
    throw std::runtime_error("invalid arguments");
  }

  if (cfg.cpuCount <= 0) throw std::runtime_error("cpuCount must be > 0");
  if (cfg.quantaUs <= 0) throw std::runtime_error("quantaUs must be > 0");

  return cfg;
}

void print_usage(const char* argv0) {
  std::cerr << "Usage:\n";
  std::cerr << "  " << argv0 << " <cpuCount> <quantaUs>\n";
  std::cerr << "  " << argv0 << " <socketPath> <cpuCount> <quantaUs>\n";
  std::cerr << "\nOptional flags:\n";
  std::cerr << "  --no-meta\n";
  std::cerr << "\nNotes:\n";
  std::cerr << "  - If socketPath is omitted, default is ./event.socket\n";
}

}  // namespace alfs::utils
