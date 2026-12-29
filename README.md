# MyRTOS — AUTOSAR OS (ECC2, SC1) for ARM Cortex-M3 / Cortex-M4F

![OS SIL CI](https://github.com/<your-username>/<your-repo>/actions/workflows/os_ci.yml/badge.svg)

A portable, statically configured, MISRA C:2012-oriented **AUTOSAR OS (ECC2, Scalability Class 1)** / **OSEK OS 2.2.3** real-time kernel designed for **ARM Cortex-M4F (STM32F401CCU6)** with a single-flag compile-time option for **ARM Cortex-M3 (e.g., STM32F103)**.

---

## Features

| Category | Capabilities |
| :--- | :--- |
| **Conformance Class** | **ECC2** (Extended tasks + Basic tasks with multiple activations) |
| **Scalability Class** | **SC1** (Counters, Alarms, Schedule Tables, OSEK OS base) |
| **Task Management** | `ActivateTask`, `TerminateTask`, `ChainTask`, `GetTaskID`, `GetTaskState`, `Schedule` |
| **Event Control (ECC2)** | `SetEvent`, `ClearEvent`, `GetEvent`, `WaitEvent` |
| **Resource Management** | Priority Ceiling Protocol (`GetResource`, `ReleaseResource`), LIFO release check |
| **Counters & Alarms** | `GetCounterValue`, `GetElapsedValue`, `IncrementCounter`, `GetAlarmBase`, `GetAlarm`, `SetRelAlarm`, `SetAbsAlarm`, `CancelAlarm` |
| **Schedule Tables (SC1)** | `StartScheduleTableRel`, `StartScheduleTableAbs`, `StopScheduleTable`, `NextScheduleTable`, `GetScheduleTableStatus` |
| **Interrupt Control** | `DisableAllInterrupts`, `EnableAllInterrupts`, `SuspendAllInterrupts`, `ResumeAllInterrupts`, `SuspendOSInterrupts`, `ResumeOSInterrupts` |
| **Execution Control & Hooks** | `StartOS`, `ShutdownOS`, weak hooks (`ErrorHook`, `PreTaskHook`, `PostTaskHook`, `StartupHook`, `ShutdownHook`) |
| **Safety** | Stack overflow canary (`0xDEADBEEFUL`) checked on tick and context switch, `PSP` bounds check, bounded string copy, overflow-safe counter math |
| **Portability** | Zero vendor header dependency in RTOS core — direct Cortex-M SCS/SysTick/SCB registers |
| **Verification Helper** | [Os_Dwt.h](RTOS/inc/Os_Dwt.h) DWT `CYCCNT` helper for measuring tick period, jitter, and switch latency without a logic analyzer |

---

## Target Portability

Switch MCU core and clock via compiler `-D` flags (or edit [Cortexmx_OsPorting.h](RTOS/inc/Cortexmx_OsPorting.h)):

### STM32F401CCU6 (Cortex-M4F, Default)
```bash
arm-none-eabi-gcc -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard \
  -DOS_TARGET_CORE=OS_CORE_CM4 \
  -DOS_CPU_CLOCK_HZ=16000000UL \
  -DOS_TICK_RATE_HZ=1000UL \
  -Wall -Wextra -Werror -Wconversion -Wsign-conversion \
  -Wstrict-prototypes -Wmissing-prototypes -Wshadow -Wundef -std=gnu99 -O2 \
  -I RTOS -I RTOS/inc -c RTOS/*.c
```
*(Set `OS_CPU_CLOCK_HZ=84000000UL` when running from the 84 MHz PLL.)*

### Cortex-M3 (e.g., STM32F103, 8 MHz HSI)
```bash
arm-none-eabi-gcc -mcpu=cortex-m3 -mthumb -mfloat-abi=soft \
  -DOS_TARGET_CORE=OS_CORE_CM3 \
  -DOS_CPU_CLOCK_HZ=8000000UL \
  -DOS_TICK_RATE_HZ=1000UL \
  -Wall -Wextra -Werror -Wconversion -Wsign-conversion \
  -Wstrict-prototypes -Wmissing-prototypes -Wshadow -Wundef -std=gnu99 -O2 \
  -I RTOS -I RTOS/inc -c RTOS/*.c
```

---

## Repository Structure

```text
.
├── .github/workflows/
│   └── os_ci.yml                 # Automated CI: unit tests, gcov, cppcheck, MISRA, M4F & M3 cross-compile, Pages deploy
├── RTOS/
│   ├── OS.c                      # Public AUTOSAR/OSEK APIs & SVC/ISR dispatch
│   ├── Scheduler.c               # Ready queue, priority ceiling, events, counters, alarms, schedule tables, PendSV
│   ├── Cortexmx_OsPorting.c      # Portable Cortex-M3/M4 exception handlers, SVC, first-task launch, SysTick
│   ├── Systick.c                 # Portable SysTick driver (no vendor header dependency)
│   ├── Systick.h
│   ├── MyRtos_FIFO.c             # Circular ready-queue FIFO
│   ├── Os_Cfg.c                  # Compile-time task, counter, alarm, and schedule table config
│   └── inc/
│       ├── OS.h                  # Public OS API declarations
│       ├── Os_Types.h            # AUTOSAR/OSEK types and status codes
│       ├── Os_Cfg.h              # Configured object IDs
│       ├── Scheduler.h           # TCB, Resource, Counter, Alarm, ScheduleTable structs & internal APIs
│       ├── Cortexmx_OsPorting.h  # Core selection, clock config, critical sections, SCB/CPACR
│       ├── Os_Dwt.h              # DWT CYCCNT measurement helper (no logic analyzer needed)
│       ├── Reg_eSys_Systick.h    # Portable Cortex-M SysTick & SCB register map
│       ├── MyRtos_FIFO.h
│       ├── Std_Types.h
│       ├── Platform_types.h
│       ├── Compiler.h
│       └── Compiler_Cfg.h
├── tests/
│   ├── test_os.c                 # Host unit tests (FIFO, counter wrap, ceiling, delay, alarm, schedule tables)
│   └── host_port/                # Host stub headers for running tests with gcc + gcov
├── docs/
│   ├── Defect_Log.md             # Defects found & resolved during development and static analysis
│   ├── Coverage_Justification.md # gcov coverage results & justification for target-only code
│   └── Test_Plan_and_DWT_Guide.md# Risk-based test plan (Phases 0–5, T1–T8) & DWT guide
├── diagrams/
│   └── myRTOS_UML_Diagrams.pdf   # Architecture & UML diagrams
└── Inc/                          # Reference CMSIS / STM32F103 startup & linker files
```

---

## Verification Summary

| Phase | Activity | Status |
| :--- | :--- | :--- |
| **0** | Strict compiler analysis (`-Wall -Wextra -Werror -Wconversion -Wsign-conversion -Wshadow -Wundef`) | **PASS** (0 warnings, M4F & M3) |
| **0b** | `cppcheck` + `cppcheck --addon=misra` | Configured in [os_ci.yml](.github/workflows/os_ci.yml) |
| **1** | Host unit tests (`tests/test_os.c`) + `gcov -b` | **PASS** (108/108 assertions; `MyRtos_FIFO.c`: 97.30% line, 100.00% branch executed) |
| **2** | Target smoke test & 1 ms tick confirmation via **DWT `CYCCNT`** | Ready — see [Test_Plan_and_DWT_Guide.md](docs/Test_Plan_and_DWT_Guide.md) |
| **3–5** | On-target T1–T8, fault injection, and soak test | Planned (requires STM32F401CCU6 startup/linker script) |

### Running Host Tests Locally

```bash
gcc -Wall -Wextra -Werror --coverage \
  -include tests/host_port/Cortexmx_OsPorting.h \
  -include tests/host_port/Os_Cfg.h \
  -I tests/host_port -I RTOS/inc \
  tests/test_os.c RTOS/MyRtos_FIFO.c \
  -o tests/test_os.exe

./tests/test_os.exe
gcov -b tests/test_os-MyRtos_FIFO.gcno
```

---

## Documentation

- [Defect Log](docs/Defect_Log.md)
- [Coverage Justification](docs/Coverage_Justification.md)
- [Test Plan & DWT Cycle Counter Guide](docs/Test_Plan_and_DWT_Guide.md)
- [CI Workflow (`os_ci.yml`)](.github/workflows/os_ci.yml)
