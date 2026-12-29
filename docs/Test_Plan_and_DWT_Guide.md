# Test Plan & DWT Cycle Counter Guide (No Logic Analyzer)

## Verification Priority (By Risk)

1. **Context switch** (`r4–r11`, FPU `s16–s31` if enabled, `SP % 8`)
2. **Scheduling & activation** (priority preemption, non-preemptive, `MaxActivations`)
3. **Delays & tick** (`SysTick`, `Os_Delay`, counters, alarms, schedule tables)
4. **Resources** (priority ceiling boost/restore, LIFO release, `E_OS_RESOURCE`)
5. **Error handling** (invalid IDs, NULL pointers, wrong context, stack canary)
6. **Stress & soak** (random ISR activations, 24 h stability)

## Test Phases

| Phase | Work | Exit Criterion |
| :--- | :--- | :--- |
| **0** | Static analysis (compiler strict flags + `cppcheck --addon=misra`) | 0 unexplained warnings |
| **1** | Host unit tests (`tests/test_os.c`) | All assertions pass; `gcov -b` recorded |
| **2** | Port & smoke test: tick, first task, first switch | 1 ms tick confirmed via **DWT `CYCCNT`** |
| **3** | Functional tests on target (T1–T8 + Events + Alarms + Schedule Tables) | Every requirement has a pass/fail result |
| **4** | Race & fault injection (stack overflow, bad ID, ISR during critical window) | No hang or corrupted state |
| **5** | Timing & soak (context-switch latency, tick jitter, 24 h run) | Within predefined cycle budgets |

## Core Test Cases (T1–T8)

| ID | Test | Expected Result | Status |
| :--- | :--- | :--- | :--- |
| **T1** | Fill `r4–r11` with unique patterns in two tasks and force switches (`-O0` and `-O2`) | Patterns unchanged | Target pending |
| **T2** | Check `SP % 8` at every task entry | Always `0` | Target pending |
| **T3** | Activate a basic task 3 times (`MaxActivations = 3`), then a 4th | 3 runs; 4th returns `E_OS_LIMIT` | Target pending |
| **T4** | Call `GetTaskState` on itself during a re-activated run | `RUNNING` | Target pending |
| **T5** | Enqueue 16 items, then dequeue (host) | All 16 returned in FIFO order | **PASS** (host) |
| **T6** | Interrupt between `SUSPENDED` and `svc` in `TerminateTask` | No activation lost | Target pending |
| **T7** | Preempt a resource owner while an equal-ceiling task is ready | Owner resumes first | **PASS** (host logic) / Target pending |
| **T8** | `Os_Delay(10)` | Wakes on the 10th tick | **PASS** (host logic) / Target pending |

---

## Verifying 1 ms Tick & Context Switch **Without a Logic Analyzer**

Use the built-in ARM Cortex-M4 **DWT Cycle Counter** via [Os_Dwt.h](../RTOS/inc/Os_Dwt.h):

1. **Initialize DWT in `main()` before `StartOS()`:**
   ```c
   #include "Os_Dwt.h"

   Os_DwtStats_t g_tick_stats;

   int main(void)
   {
       Os_DwtInit();
       Os_DwtResetStats(&g_tick_stats);
       StartOS(OSDEFAULTAPPMODE);
       return 0;
   }
   ```
2. **Sample every tick inside `SysTick_Handler()`:**
   ```c
   Os_DwtRecordSample(&g_tick_stats);
   ```
3. **Inspect `g_tick_stats` in your debugger (Live Expressions / Watch window):**
   - At **16 MHz HSI**: `last_delta`, `min_delta`, and `max_delta` should cluster around **`16000` cycles** (1 ms).
   - At **84 MHz PLL**: `last_delta`, `min_delta`, and `max_delta` should cluster around **`84000` cycles** (1 ms).
   - **Tick jitter** = `max_delta - min_delta` cycles (convert with `Os_DwtCyclesToUs()`).
4. **Measure context-switch time:**
   ```c
   uint32 t0 = Os_DwtRead();
   (void)Schedule(); /* or trigger switch to higher-priority task */
   uint32 switch_cycles = Os_DwtRead() - t0;
   ```
5. **Quick clock-tree sanity check (LED + stopwatch):**
   - Toggle PC13 (STM32F401 Black Pill LED) every `1000` ticks. Time 60 toggles with a phone stopwatch — expect **60.0 s (±0.5 s)**.
