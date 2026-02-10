#pragma once

#include <cstddef>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "alfs/scheduler/Cgroup.hpp"
#include "alfs/scheduler/Task.hpp"

namespace alfs::scheduler {

// -----------------------------
// Indexed Min-Heap
// -----------------------------
//
// Why this data structure?
// - Linux CFS uses an RB-tree to keep runnable tasks ordered by vruntime.
// - This project version uses a heap instead.
// - We still need "remove arbitrary element" and "update key" in O(log n),
//   so we keep an index map: taskId -> heapIndex.
//
// Heap ordering is delegated to a "Less" functor.

template <typename Id, typename Less>
class IndexedMinHeap {
 public:
  explicit IndexedMinHeap(Less less = Less{}) : less_(less) {}

  bool empty() const { return heap_.empty(); }
  std::size_t size() const { return heap_.size(); }

  bool contains(const Id& id) const { return pos_.find(id) != pos_.end(); }

  const Id& peek() const { return heap_.front(); }

  void clear() {
    heap_.clear();
    pos_.clear();
  }

  void push(const Id& id) {
    if (contains(id)) return;
    heap_.push_back(id);
    const std::size_t idx = heap_.size() - 1;
    pos_[id] = idx;
    heapify_up(idx);
  }

  Id pop_min() {
    if (heap_.empty()) return Id{};
    const Id root = heap_.front();
    remove(root);
    return root;
  }

  void remove(const Id& id) {
    const auto it = pos_.find(id);
    if (it == pos_.end()) return;

    const std::size_t idx = it->second;
    const std::size_t last = heap_.size() - 1;

    if (idx != last) {
      swap_idx(idx, last);
    }

    pos_.erase(heap_.back());
    heap_.pop_back();

    if (idx < heap_.size()) {
      heapify_up(idx);
      heapify_down(idx);
    }
  }

  // Use this when the key of the element changed (vruntime/nice/etc.).
  void fix(const Id& id) {
    const auto it = pos_.find(id);
    if (it == pos_.end()) return;
    const std::size_t idx = it->second;
    heapify_up(idx);
    heapify_down(idx);
  }

  Less& less() { return less_; }
  const Less& less() const { return less_; }

 private:
  std::vector<Id> heap_;
  std::unordered_map<Id, std::size_t> pos_;
  Less less_;

  void swap_idx(std::size_t i, std::size_t j) {
    std::swap(heap_[i], heap_[j]);
    pos_[heap_[i]] = i;
    pos_[heap_[j]] = j;
  }

  void heapify_up(std::size_t idx) {
    while (idx > 0) {
      const std::size_t p = (idx - 1) / 2;
      if (!less_(heap_[idx], heap_[p])) break;
      swap_idx(idx, p);
      idx = p;
    }
  }

  void heapify_down(std::size_t idx) {
    while (true) {
      const std::size_t l = idx * 2 + 1;
      const std::size_t r = idx * 2 + 2;
      std::size_t smallest = idx;

      if (l < heap_.size() && less_(heap_[l], heap_[smallest])) smallest = l;
      if (r < heap_.size() && less_(heap_[r], heap_[smallest])) smallest = r;

      if (smallest == idx) break;
      swap_idx(idx, smallest);
      idx = smallest;
    }
  }
};

// -----------------------------
// Comparators
// -----------------------------

// Ordering: (task.vruntime, task.id)
struct TaskLess {
  const std::unordered_map<std::string, Task>* tasks = nullptr;

  bool operator()(const std::string& a, const std::string& b) const {
    if (tasks == nullptr) return a < b;

    const auto ia = tasks->find(a);
    const auto ib = tasks->find(b);

    const long long va = (ia == tasks->end()) ? 0 : ia->second.vruntime;
    const long long vb = (ib == tasks->end()) ? 0 : ib->second.vruntime;

    if (va != vb) return va < vb;
    return a < b;  // deterministic tie-breaker
  }
};

// Ordering: (cgroup.vruntime, cgroup.id)
struct CgroupLess {
  const std::unordered_map<std::string, Cgroup>* cgroups = nullptr;

  bool operator()(const std::string& a, const std::string& b) const {
    if (cgroups == nullptr) return a < b;

    const auto ia = cgroups->find(a);
    const auto ib = cgroups->find(b);

    const long long va = (ia == cgroups->end()) ? 0 : ia->second.vruntime;
    const long long vb = (ib == cgroups->end()) ? 0 : ib->second.vruntime;

    if (va != vb) return va < vb;
    return a < b;
  }
};

using TaskRunQueue = IndexedMinHeap<std::string, TaskLess>;
using CgroupRunQueue = IndexedMinHeap<std::string, CgroupLess>;

}  // namespace alfs::scheduler
