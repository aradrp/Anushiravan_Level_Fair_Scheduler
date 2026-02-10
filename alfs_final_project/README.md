# ALFS Scheduler (Final)

این ریپو یک پیاده‌سازی **CFS-Style Fair Scheduler** برای پروژه‌ی ALFS است که روی ورودی‌های JSON از طریق **Unix Domain Socket** کار می‌کند و برای هر `vtime` یک خروجی `SchedulerTick` تولید می‌کند.

> ✅ کد به‌شکل ماژولار در پوشه‌های `include/` و `src/` پخش شده است.

## Build

```bash
mkdir -p build
cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . -j
```

خروجی executable:

```bash
./alfs_sched
```

## Run

فرمت‌های قابل قبول (برای سازگاری با تستر):

```bash
./alfs_sched <cpuCount> <quantaUs>
./alfs_sched <socketPath> <cpuCount> <quantaUs>
```

- اگر `socketPath` ندهید، پیش‌فرض `./event.socket` است.
- برنامه تلاش می‌کند ابتدا به‌عنوان client به سوکت وصل شود؛ اگر موفق نشود، به‌عنوان server روی همان مسیر listen می‌کند (برای راحتی تست محلی).

## I/O

- **ورودی:** هر پیام روی سوکت یک JSON است که شکل کلی‌اش:

```json
{
  "vtime": 0,
  "events": [
    {"action": "TASK_CREATE", "taskId": "T1", "nice": 0}
  ]
}
```

- **خروجی:** یک آرایه‌ی JSON از `SchedulerTick` ها (به‌صورت streaming چاپ می‌شود ولی شکل نهایی یک JSON Array است).

```json
{
  "vtime": 0,
  "schedule": ["T1", "idle"],
  "meta": {
    "preemptions": 0,
    "migrations": 0,
    "runnableTasks": ["T1"],
    "blockedTasks": []
  }
}
```

> نکته مهم: خروجی tick `k+1` تا وقتی ورودی tick `k` نرسیده باشد چاپ نمی‌شود.

## Scripts (local)

در پوشه‌ی `scripts/` چند سناریوی نمونه هست. برای ارسال فریم‌ها:

```bash
# Terminal 1
./build/alfs_sched ./event.socket 2 1000

# Terminal 2
python3 scripts/send_frames.py ./event.socket scripts/scenarios/basic.json
```

## Tests

تست‌ها با CTest:

```bash
cd build
ctest --output-on-failure
```

## Documentation

گزارش کامل و توضیحات طراحی در فایل زیر است:

- `REPORT.md`
