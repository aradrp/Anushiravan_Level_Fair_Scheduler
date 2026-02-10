# Anushiravan_Level_Fair_Scheduler
Operating system project
Anushiravan Level Fair Scheduler (ALFS) is an event-driven, CFS-style CPU scheduler simulator written in C++17, designed for operating systems education and research.

This project implements proportional-share scheduling using vruntime, nice weights, and hierarchical cgroup fairness, closely inspired by the Linux Completely Fair Scheduler (CFS). The scheduler supports multi-CPU systems, task affinity, CPU quotas/periods, and group scheduling, while remaining fully deterministic and testable.

ALFS communicates via Unix Domain Sockets (UDS) and processes scheduling events provided as JSON time frames, producing per-tick scheduling decisions in JSON format. The internal run queues are implemented using an indexed min-heap, enabling efficient O(log n) insertion, deletion, and priority updates.

Key features:

CFS-style vruntime-based fairness

Hierarchical scheduling with cgroups (shares, quota, period, cpuMask)

Multi-CPU scheduling with migration and preemption tracking

Task lifecycle events (create, block, unblock, yield, exit, affinity, nice)

Deterministic simulation suitable for testing and evaluation

Modular design with unit tests and CMake build system

This project is intended as a didactic scheduler simulator, bridging theoretical scheduling algorithms (CFS, EEVDF concepts) with practical implementation details.
