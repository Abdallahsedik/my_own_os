# MyRTOS — AUTOSAR OS (ECC2, SC1) for ARM Cortex-M3 / Cortex-M4F

![OS SIL CI](https://github.com/abdallahsedik/my_own_os/actions/workflows/os_ci.yml/badge.svg)

**[Live V&V Dashboard](https://abdallahsedik.github.io/my_own_os/)**

A portable, statically configured **AUTOSAR OS (ECC2, Scalability Class 1)** / **OSEK OS 2.2.3** real-time kernel designed for **ARM Cortex-M4F (STM32F401CCU6)** with a single-flag compile-time option for **ARM Cortex-M3 (e.g., STM32F103)**.

## Features

| Category | Capabilities |
| :--- | :--- |
| **Conformance Class** | **ECC2** (Extended tasks + Basic tasks with multiple activations) |
| **Scalability Class** | **SC1** (Counters, Alarms, Schedule Tables, OSEK OS base) |
| **Task Management** | `ActivateTask`, `TerminateTask`, `ChainTask`, `GetTaskID`, `GetTaskState`, `Schedule` |
| **Scheduler** | O(1) priority-bitmap ready lists (priorities `0..31`, higher number = higher priority), O(1) `TaskID` lookup table |
| **Event Control (ECC2)** | `SetEvent`, `ClearEvent`, `GetEvent`, `WaitEvent` (events cleared on extended task terminate) |
| **Resource Management** | Configured `ResourceConfigTable[]` with access masks, startup ceiling validation, Priority Ceiling Protocol (`GetResource`/`ReleaseResource` taking `ResourceType`), LIFO release check, `E_OS_ACCESS` when busy/unauthorized |
| **Counters & Alarms** | `GetCounterValue`, `GetElapsedValue`, `IncrementCounter`, `GetAlarmBase`, `GetAlarm`, `SetRelAlarm`, `SetAbsAlarm`, `CancelAlarm` (wrap-safe due-or-overdue dispatch) |
| **Schedule Tables (SC1)** | `StartScheduleTableRel`, `StartScheduleTableAbs`, `StopScheduleTable`, `NextScheduleTable`, `GetScheduleTableStatus` (due-or-overdue dispatch) |
| **Interrupt Control** | `DisableAllInterrupts`, `EnableAllInterrupts`, `SuspendAllInterrupts`, `ResumeAllInterrupts`, `SuspendOSInterrupts`, `ResumeOSInterrupts` (routed through privileged SVC using per-task `BASEPRI` state) |
| **Execution Control & Fault Visibility** | `StartOS`, `ShutdownOS`, fault capture (`CFSR`, `HFSR`, `MMFAR`, `BFAR`, stacked `PC`/`LR`/`R0`/`xPSR`, `PSP`, `MSP`, `EXC_RETURN`) into `g_os_fault_info`, diagnostic weak hooks |
| **Safety** | Stack overflow canary (`0xDEADBEEFUL`) checked after first task launch on tick and context switch, `PSP` bounds check, bounded string copy, overflow-safe counter math |
| **FPU Support (Cortex-M4F)** | Per-task `EXC_RETURN` saved/restored in `PendSV_Handler`, `FPCCR` lazy stacking (`ASPEN`/`LSPEN`) disabled |
| **Portability** | Fixed-width `<stdint.h>` types in `Platform_types.h`, zero vendor header dependency in RTOS core |
| **Verification Helper** | [Os_Dwt.h](RTOS/inc/Os_Dwt.h) DWT `CYCCNT` helper |

## Target Portability & Build

### STM32F401CCU6 (Cortex-M4F, Default — 16 MHz HSI)
```bash
arm-none-eabi-gcc -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard \
  -DOS_TARGET_CORE=OS_CORE_CM4 \
  -DOS_CPU_CLOCK_HZ=16000000UL \
  -Wall -Wextra -Werror -Wconversion -Wsign-conversion \
  -Wstrict-prototypes -Wmissing-prototypes -Wshadow -Wundef -ffreestanding -fno-tree-loop-distribute-patterns -std=gnu99 -O2 \
  -I RTOS -I RTOS/inc \
  -T Inc/STM32F401CCUX_FLASH.ld -nostdlib -Wl,--gc-sections \
  Inc/startup_stm32f401ccux.s Inc/system_stm32f4xx.c App/main.c \
  RTOS/OS.c RTOS/Scheduler.c RTOS/Cortexmx_OsPorting.c \
  RTOS/Systick.c RTOS/MyRtos_FIFO.c RTOS/Os_Cfg.c \
  -o myrtos_f401.elf
```
*(Pass `-DOS_CPU_CLOCK_HZ=84000000UL` when running from the 84 MHz PLL.)*

### Cortex-M3 (e.g., STM32F103, 8 MHz HSI)
```bash
arm-none-eabi-gcc -mcpu=cortex-m3 -mthumb -mfloat-abi=soft \
  -DOS_TARGET_CORE=OS_CORE_CM3 \
  -DOS_CPU_CLOCK_HZ=8000000UL \
  -Wall -Wextra -Werror -Wconversion -Wsign-conversion \
  -Wstrict-prototypes -Wmissing-prototypes -Wshadow -Wundef -std=gnu99 -O2 \
  -I RTOS -I RTOS/inc -c RTOS/*.c
```

## Running Host Unit Tests (Links Real `Scheduler.c` & `OS.c`)

```bash
gcc -Wall -Wextra -Werror --coverage \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  -include tests/host_port/Cortexmx_OsPorting.h \
  -include tests/host_port/Os_Cfg.h \
  -I tests/host_port -I RTOS/inc \
  tests/test_os.c RTOS/OS.c RTOS/Scheduler.c RTOS/MyRtos_FIFO.c \
  -o tests/test_os

./tests/test_os
```

## Verification Summary

| Phase | Activity | Status |
| :--- | :--- | :--- |
| **0** | Strict compiler analysis (`-Wall -Wextra -Werror -Wconversion -Wsign-conversion -Wshadow -Wundef`) + STM32F401CCU6 link check | Configured in [os_ci.yml](.github/workflows/os_ci.yml) |
| **0b** | `cppcheck` + `cppcheck --addon=misra` (strict `--error-exitcode=1`, no `\|\| true`) | Configured in [os_ci.yml](.github/workflows/os_ci.yml) |
| **1** | Host unit tests (`tests/test_os.c` linking real `Scheduler.c`, `OS.c`, `MyRtos_FIFO.c` under ASan/UBSan + `gcov`) | Configured in [os_ci.yml](.github/workflows/os_ci.yml) |
| **2–5** | On-target smoke test, T1–T8, fault injection, and soak test | Planned — see [Test_Plan_and_DWT_Guide.md](docs/Test_Plan_and_DWT_Guide.md) |

## Repository Structure

```text
.
├── .github/workflows/os_ci.yml   # CI: real host tests + ASan/UBSan + gcov, strict cppcheck/MISRA, F401 link, M3 compile
├── App/main.c                    # Sample STM32F401CCU6 app (task1, task2, task3, main)
├── Inc/
│   ├── STM32F401CCUX_FLASH.ld    # STM32F401CCU6 linker script (256K Flash, 64K SRAM)
│   ├── startup_stm32f401ccux.s   # Full STM32F401 vector table + Reset_Handler
│   └── system_stm32f4xx.c        # Minimal SystemInit (16 MHz HSI + FPU CPACR)
├── RTOS/                         # Kernel sources & headers (zero vendor dependency)
├── tests/                        # Real host harness linking Scheduler.c, OS.c, MyRtos_FIFO.c
├── docs/                         # Defect log, coverage justification, test plan
└── diagrams/                     # Architecture & UML diagrams
```
