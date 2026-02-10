#include "alfs/scheduler/Event.hpp"

#include <algorithm>
#include <cctype>

namespace alfs::scheduler {

static void trim(std::string& s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
}

std::string normalize_action(std::string action) {
  trim(action);

  // Uppercase for robustness.
  std::transform(action.begin(), action.end(), action.begin(), [](unsigned char c) {
    return static_cast<char>(std::toupper(c));
  });

  // Common aliases.
  if (action == "TASK_WAKE") return "TASK_UNBLOCK";
  if (action == "TASK_UNBLOCK") return "TASK_UNBLOCK";

  if (action == "TASK_SET_NICE") return "TASK_SETNICE";
  if (action == "TASK_SETNICE") return "TASK_SETNICE";

  if (action == "TASK_SET_AFFINITY") return "TASK_SET_AFFINITY";

  return action;
}

}  // namespace alfs::scheduler
