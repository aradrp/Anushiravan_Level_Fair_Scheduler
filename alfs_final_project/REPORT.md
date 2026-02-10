# گزارش فنی پروژه ALFS Scheduler (نسخه نهایی)

این گزارش توضیح می‌دهد سیستم زمان‌بند (Scheduler) پروژه‌ی ALFS چگونه کار می‌کند، چرا هر بخش با این روش پیاده‌سازی شده، و چه trade-off هایی نسبت به گزینه‌های دیگر دارد.

---

## 1) تصویر کلی سیستم

این برنامه یک **Scheduler شبیه CFS** است که:

- ورودی را به‌صورت فریم‌های زمانی (`TimeFrame`) روی **Unix Domain Socket** دریافت می‌کند.
- هر فریم مربوط به یک `vtime` یکتا است و شامل آرایه‌ای از رویدادهاست.
- پس از دریافت فریم `vtime = k`، Scheduler رویدادهای همان تیک را اعمال می‌کند، سپس برنامه‌ی اجرای CPUها را برای همان تیک تصمیم می‌گیرد و خروجی `SchedulerTick` می‌سازد.
- خروجی به‌شکل یک **JSON Array** چاپ می‌شود (اما در عمل به صورت streaming تولید می‌شود).

**قفل کردن ترتیب:** تا وقتی فریم تیک `k` نرسیده، خروجی تیک `k+1` چاپ نمی‌شود (حتی اگر فریم‌ها out-of-order برسند).

---

## 2) ساختار کد و ماژول‌ها

ساختار فولدرها مطابق خواسته‌ی پروژه:

- `include/alfs/utils/`
  - `Json.hpp`: پارسر مینیمال JSON + استخراج object از stream
  - `Socket.hpp`: wrapper ساده برای Unix Domain Socket
  - `Config.hpp`: پارس آرگومان‌ها

- `include/alfs/scheduler/`
  - `Task.hpp`: مدل Task
  - `Cgroup.hpp`: مدل Cgroup
  - `RunQueue.hpp`: min-heap ایندکس‌دار برای حذف/آپدیت O(log n)
  - `Scheduler.hpp`: کلاس Scheduler و خروجی tick
  - `Event.hpp`: نرمال‌سازی نام رویدادها (alias ها)

- `src/`
  - `main.cpp`: حلقه‌ی I/O روی سوکت + gating روی vtime + چاپ JSON
  - `scheduler/*.cpp`: منطق Scheduler، Cgroup، Event
  - `utils/*.cpp`: Socket و Config

---

## 3) مدل داده (Data Model) و اینواریانت‌ها

### 3.1) Task
در `Task.hpp`:

- `taskId` (string)
- `state`: `Runnable | Blocked | Exited`
- `nice` و `weight` (نگاشت دقیق nice->weight مثل لینوکس)
- `vruntime` (برای عدالت CFS)
- `affinityMask` (bitmask)
- `cgroupId`
- پشتیبانی `CPU_BURST`:
  - `burstRemaining` (تعداد تیک باقی‌مانده)
  - `burstCpu` (CPU پین‌شده برای کاهش migration و deterministic بودن)
- شمارنده‌ها:
  - `runtimeUsedUs`, `preemptions`, `migrations`

### 3.2) Cgroup
در `Cgroup.hpp`:

- `cpuShares`: وزن گروه (hierarchical fairness)
- `cpuQuotaUs / cpuPeriodUs`: محدودیت مصرف CPU
- `cpuMask`: محدودیت CPUها
- حسابداری quota:
  - `periodIndex`, `usedUs`
- عدالت گروهی:
  - `vruntime` گروه

### 3.3) اینواریانت‌ها
چک‌های منطقی که طراحی بر اساس آن‌هاست:

1) هر Task فقط در یک state است.
2) هر CPU در هر tick حداکثر یک Task را اجرا می‌کند (یا `idle`).
3) یک Task فقط وقتی می‌تواند روی CPU اجرا شود که:
   - `task.affinityMask` آن CPU را اجازه دهد
   - و `cgroup.cpuMask` آن CPU را اجازه دهد
   - (یعنی تقاطع دو ماسک)
4) quota: اگر `usedUs + quantaUs > cpuQuotaUs` باشد، آن cgroup در آن tick اجازه گرفتن CPU جدید ندارد.

---

## 4) چرا CFS و vruntime؟

ایده‌ی CFS این است که به جای دادن «کوانتوم ثابت به هر Task»، تلاش کند زمان CPU را به صورت **تناسبی و عادلانه** تقسیم کند.

- هر Task یک `vruntime` دارد که با اجرای CPU افزایش می‌یابد.
- Task با `vruntime` کمتر یعنی در گذشته CPU کمتری گرفته، پس در آینده «اولویت» بیشتری دارد.

### 4.1) نگاشت nice → weight
لینوکس برای `nice` های مختلف وزن‌های ثابت دارد (`prio_to_weight[]`).
در این پروژه همان جدول پیاده‌سازی شده تا رفتار دقیق‌تر باشد.

### 4.2) فرمول افزایش vruntime
در هر tick (به اندازه‌ی `quantaUs`) برای Task اجرا شده:

```
Δvruntime_task = (quantaUs * 1024) / weight
```

- وزن بیشتر ⇒ افزایش vruntime کمتر ⇒ CPU بیشتری در بلندمدت

---

## 5) ساختار داده RunQueue: چرا Heap و چطور درستش کردیم؟

### 5.1) نیازمندی‌های عملیاتی
RunQueue باید این عملیات را سریع انجام دهد:

- `push(task)`
- `pop_min()` / `peek_min()`
- `remove(taskId)` (حذف دلخواه)
- `fix(taskId)` (وقتی vruntime تغییر کرد)

Heap معمولی فقط `push/pop` را خوب انجام می‌دهد. برای `remove` و `fix` باید **بدانیم هر task کجای heap است**.

### 5.2) Indexed Min-Heap
در `RunQueue.hpp` یک Heap نوشتیم که:

- یک `vector` به عنوان heap دارد.
- یک `unordered_map<id, index>` دارد.

بنابراین:

- `remove` با پیدا کردن index و swap با آخر و heapify انجام می‌شود.
- `fix` با heapify_up/down انجام می‌شود.

پیچیدگی‌ها:

- `push/pop/remove/fix`: همگی **O(log n)**
- `contains`: O(1)

### 5.3) چرا Linux از RB-tree استفاده می‌کند؟ (Bonus 1)

RB-tree مزیت‌های مهمی برای CFS دارد:

- **min همیشه سمت چپ‌ترین نود است** ⇒ گرفتن min سریع
- ولی مهم‌تر: RB-tree اجازه می‌دهد **یک Task را بر اساس کلیدش حذف/جا‌به‌جا کنیم** و ساختار مرتب‌شده حفظ شود.
- همچنین می‌تواند اجازه دهد عملیات‌هایی مثل iterate روی بازه‌ی vruntime بهینه‌تر شود.

Heap ساده‌تر است، ولی:

- برای پیدا کردن «یک عنصر خاص» بدون indexMap کند است.
- max را به راحتی نمی‌دهد (ما برای max_vruntime scan کردیم).

در این پروژه Heap به خاطر سادگی و نیاز پروژه انتخاب شده و کمبودهایش با indexMap جبران شده است.

---

## 6) چند CPU و عدالت گروهی (Hierarchical CFS با cgroup cpuShares)

### 6.1) ایده‌ی fairness دو لایه
اگر فقط Task ها را مستقیم با vruntime مقایسه کنیم، cgroup با تعداد task بیشتر می‌تواند CPU بیشتری بگیرد (مشکل classic).

برای حل این:

1) بین cgroup ها یک fairness داریم (با `cgroup.vruntime` و `cpuShares`).
2) داخل هر cgroup هم fairness بین task ها داریم (با `task.vruntime` و `nice/weight`).

### 6.2) انتخاب Task در هر tick
برای هر CPU آزاد:

1) از روی `CgroupRunQueue`، گروه با کمترین `cgroup.vruntime` انتخاب می‌شود.
2) داخل آن گروه، از روی `TaskRunQueue`، task با کمترین `task.vruntime` انتخاب می‌شود.
3) سپس group و task حسابداری می‌شوند.

### 6.3) فرمول افزایش vruntime گروه
برای هر CPU که در یک tick به یک cgroup اختصاص داده می‌شود:

```
Δvruntime_cgroup = (quantaUs * 1024) / cpuShares
```

سپس `cgroup.vruntime += Δvruntime_cgroup`.

> نکته: برای چند CPU، اگر یک cgroup همزمان روی 2 CPU اجرا شود، در همان tick دوبار charge می‌شود؛ بنابراین سهم گروه در مجموع CPUها رعایت می‌شود.

---

## 7) Quota/Period و Throttling (Bonus 4 محور اصلی)

برای quota:

- در ابتدای هر tick با `refresh_period(nowUs)` بررسی می‌کنیم وارد period جدید شده‌ایم یا نه.
- اگر period عوض شد، `usedUs = 0`.
- هنگام تخصیص CPU، اگر `usedUs + quantaUs > cpuQuotaUs`، آن cgroup در این tick دیگر CPU جدید نمی‌گیرد.

این مدل دقیق‌تر از این است که فقط بعد از پایان tick چک کنیم، چون در multi-CPU ممکن است یک گروه در یک tick چند بار از quota رد شود.

---

## 8) Affinity و cpuMask

قانون eligibility:

```
allowedMask = task.affinityMask & cgroup.cpuMask
```

اگر بیت مربوط به CPU مورد نظر ست نباشد، task روی آن CPU انتخاب نمی‌شود.

پیاده‌سازی:

- `effective_mask(task)` همین تقاطع را می‌سازد.
- هم در scheduling نرمال و هم در CPU_BURST enforce می‌شود.

---

## 9) CPU_BURST (حالت ویژه)

`CPU_BURST` یعنی یک task برای `duration` tick CPU-intensive است و Scheduler دیگر vruntime آن را track نمی‌کند.

پیاده‌سازی:

- task از heap معمولی حذف می‌شود.
- `burstRemaining` ذخیره می‌شود.
- Scheduler در هر tick اول burst ها را (deterministic) روی CPUها قرار می‌دهد.
- اگر burst اجرا شود:
  - `burstRemaining--`
  - `vruntime task` ثابت می‌ماند
  - ولی **cgroup همچنان charge می‌شود** (هم برای fairness گروهی هم quota)
- بعد از اتمام burst، task دوباره به runqueue برمی‌گردد.

چرا task را از heap خارج کردیم؟

- اگر داخل heap بماند و vruntime آپدیت نشود، ممکن است همیشه min باقی بماند و starvation شدید ایجاد کند.
- خارج کردن از heap اجازه می‌دهد رفتار burst را جدا و شفاف پیاده کنیم و در عین حال quota/group fairness را کنترل کنیم.

---

## 10) شمارش Preemption و Migration و Meta Output (Bonus)

### 10.1) Migration
اگر task در tick قبلی روی CPU A بوده و این tick روی CPU B باشد ⇒ migration++.

### 10.2) Preemption
اگر task در tick قبلی running بوده ولی این tick:

- هنوز Runnable است
- و در همین tick voluntarily stop نکرده (block/exit/yield)
- و این tick scheduled نشده

⇒ preemption++.

این تعریف باعث می‌شود block/exit/yield که رفتار داوطلبانه هستند به‌عنوان preempt حساب نشوند.

### 10.3) meta
در خروجی `meta` شامل:

- `preemptions`
- `migrations`
- `runnableTasks`
- `blockedTasks`

لیست‌ها sorted هستند تا خروجی deterministic باشد.

---

## 11) Load balancing و سیاست مهاجرت (Bonus 2)

در این طراحی RunQueue ها **global** هستند (در سطح cgroup و task).
نتیجه:

- load balancing تا حد زیادی «خودبه‌خود» رخ می‌دهد چون هر CPU از روی کمترین vruntime انتخاب می‌کند.
- برای جلوگیری از oscillation شدید در multi-CPU، ما **group vruntime را همان لحظه‌ی assignment شارژ می‌کنیم** (نه آخر tick). این باعث می‌شود در همان tick، CPUهای بعدی احتمالاً سراغ گروه‌های دیگر بروند.

در دفاع شفاهی می‌توانید توضیح دهید:

- این مدل شبیه تصمیم‌گیری sequential در یک tick است و تا حدی از تخصیص تمام CPUها به یک گروه جلوگیری می‌کند.
- در سیستم واقعی، lock contention و parallel scheduling ممکن است تخصیص همزمان ایجاد کند و این oscillation طبیعی است؛ اما برای شبیه‌ساز deterministic، شارژ لحظه‌ای رفتار پایدارتر می‌دهد.

---

## 12) مقایسه با الگوریتم‌های دیگر (Bonus: حداقل 2 مقاله)

### 12.1) EEVDF (Earliest Eligible Virtual Deadline First)
EEVDF الگوریتمی است که در نسخه‌های جدید لینوکس برای بهبود latency و کنترل بهتر fairness معرفی شده است.
ایده‌ی ساده‌شده:

- هر task یک «deadline مجازی» دارد.
- بین task هایی که eligible هستند، آن که deadline زودتری دارد انتخاب می‌شود.

مزیت‌ها:

- latency بهتر برای interactive workload ها
- کنترل بهتر نسبت به صرفاً min vruntime

### 12.2) BFS / MuQSS (Brain F*** Scheduler)
این خانواده از زمان‌بندها هدفشان سادگی و responsiveness در دسکتاپ است:

- داده‌ساختارهای ساده‌تر
- رفتار قابل پیش‌بینی برای تعداد محدود CPU/task

Trade-off:

- در مقیاس بزرگ (server/workload سنگین)، CFS/EEVDF معمولاً بهتر عمل می‌کنند.

> در دفاع می‌توانید بگویید: پروژه‌ی ALFS به صورت آموزشی CFS-Style را هدف گرفته چون مدل vruntime و مفهوم fairness نسبتاً استاندارد و قابل تحلیل است.

---

## 13) Big.LITTLE و تفاوت latency vs throughput (Bonus 3)

در معماری‌های heterogeneous مثل ARM big.LITTLE:

- هسته‌های big: سریع‌تر، مصرف انرژی بیشتر
- هسته‌های LITTLE: کندتر، مصرف انرژی کمتر

چالش زمان‌بندی:

- اگر هدف throughput باشد، می‌خواهیم کارهای سنگین روی big قرار بگیرند.
- اگر هدف latency باشد، ممکن است کارهای interactive را اولویت بدهیم حتی اگر مصرف انرژی بیشتر شود.

Schedulerهای مدرن معمولاً:

- **capacity-aware** هستند: ظرفیت CPU را در تصمیم‌گیری لحاظ می‌کنند.
- **energy-aware** هستند: هزینه‌ی انرژی و migration را لحاظ می‌کنند.

در این پروژه ورودی برای ظرفیت CPU نداریم، پس پیاده‌سازی مستقیم Big.LITTLE ممکن نیست؛ اما در گزارش و دفاع می‌توان توضیح داد که اگر capacity اضافه شود، باید:

- `Δvruntime` را با capacity scaling تنظیم کنیم.
- placement policy را از pure fairness به capacity+fairness تغییر دهیم.

---

## 14) نکات deterministic و تست‌پذیری

برای اینکه خروجی قابل مقایسه و پایدار باشد:

- tie-breaker در heap ها بر اساس `id` است.
- ترتیب CPU در scheduling همیشه از 0 به بالا است.
- meta lists sorted هستند.
- CPU_BURST ها بر اساس taskId sort می‌شوند.

---

## 15) سناریوهای پیشنهادی تست

1) یک CPU، دو task با nice متفاوت
2) block/unblock وسط کار
3) yield و بررسی `vruntime = max_vruntime`
4) affinity محدود به یک CPU
5) چند CPU و بررسی migration/preemption
6) quota و throttle شدن cgroup
7) task_move_cgroup و تاثیر shares/mask

در پوشه‌ی `scripts/scenarios/` چند نمونه آماده گذاشته شده.

---

## 16) منابع پیشنهادی برای رفرنس در گزارش/دفاع

> نکته: داخل کد به‌خاطر عدم نیاز تستر لینک‌ها را نیاوردیم، اما برای گزارش کتبی شما این‌ها مفیدند:

- Linux Scheduler docs و پیاده‌سازی `prio_to_weight` در `sched/fair.c`
- مقاله‌های EEVDF و توضیحات merge شدن در لینوکس
- مقالات Energy Aware Scheduling و Big.LITTLE (ARM)

اگر خواستی، می‌تونم همین بخش منابع را با فرمت IEEE/APA هم برات آماده کنم.

---

## 17) منابع (قابل ارجاع در دفاع)

### 17.1) زمان‌بندی متناسب‌سهم (Proportional Share)

- Carl A. Waldspurger, William E. Weihl — **Lottery Scheduling: Flexible Proportional-Share Resource Management** (OSDI 1994)
  - PDF: https://www.waldspurger.org/carl/papers/lottery-osdi94.pdf

- Carl A. Waldspurger, William E. Weihl — **Stride Scheduling: Deterministic Proportional-Share Resource Management** (MIT/LCS/TM-528, 1995)
  - PDF: https://waldspurger.org/carl/papers/stride-mit-tm528.pdf

### 17.2) EEVDF

- Ion Stoica, Hussein Abdel-Wahab — **Earliest Eligible Virtual Deadline First: A Flexible and Accurate Mechanism for Proportional Share Resource Allocation** (TR-95-22, 1995)
  - PDF (Berkeley mirror): https://people.eecs.berkeley.edu/~istoica/papers/eevdf-tr-95.pdf

- Linux Kernel Documentation — **EEVDF Scheduler**
  - https://docs.kernel.org/scheduler/sched-eevdf.html

- LWN.net (تحلیل پیاده‌سازی در لینوکس) — **An EEVDF CPU scheduler for Linux**
  - https://lwn.net/Articles/925371/

### 17.3) Big.LITTLE / Energy-Aware Scheduling

- Linux Kernel Documentation — **Energy Aware Scheduling (EAS)**
  - https://www.kernel.org/doc/html/latest/scheduler/sched-energy.html

- (Elsevier) — **Dynamic partitioned scheduling of real-time tasks on ARM big.LITTLE architectures**
  - https://www.sciencedirect.com/science/article/pii/S0164121220302764

- Springer — **Workload Type-Aware Scheduling on big.LITTLE Platforms**
  - PDF: https://link.springer.com/content/pdf/10.1007/978-3-319-65482-9_1
