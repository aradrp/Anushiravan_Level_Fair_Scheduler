#pragma once

#include <string>

namespace alfs::scheduler {

// We keep event handling string-based to stay 100% compatible with the judge
// (unknown events are simply ignored).
//
// This helper normalizes a few common "alias" names that appear in student notes
// (e.g., TASK_WAKE vs TASK_UNBLOCK) without breaking the official schema.
std::string normalize_action(std::string action);

}  // namespace alfs::scheduler
