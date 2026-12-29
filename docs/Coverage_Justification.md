# Coverage Justification — MyRTOS

## Measured Host Unit Test Coverage (`gcov -b`)

| Module | Line Coverage | Notes |
| :--- | :--- | :--- |
| `RTOS/MyRtos_FIFO.c` | **97.3%** (36/37 lines, 100% branches executed) | Remaining untaken sub-conditions are defensive `NULL` pointer checks on internal pointers after valid `FIFO_init()`. |
| `RTOS/Scheduler.c` | **53.1%** | Covers ready lists, task lifecycle, resources, events, counters, alarms, schedule tables, and tick/delay updates via the real `OS_SVC` dispatcher. Uncovered paths are primarily target-only `PendSV_Handler` assembly, hardware `SVC_Call`, and error branches not yet exercised. |
| `RTOS/OS.c` | **18.8%** | Covers the public API wrappers routed through the synthetic host `OS_SVC_Call`. Uncovered paths are primarily `Start_OS()` (which enters `OS_LaunchFirstTask` and never returns on target) and unexercised API wrappers. |

## Host vs. Target Coverage Scope

The following modules/paths contain ARM Cortex-M assembly or hardware register accesses and must be verified on target hardware (STM32F401CCU6 / Cortex-M3):

- `RTOS/Cortexmx_OsPorting.c`: `SVC_Handler`, `OS_LaunchFirstTask`, `SysTick_Handler`, `HW_Init`, fault traps (`HardFault_Handler`, `MemManage_Handler`, `BusFault_Handler`, `UsageFault_Handler`).
- `RTOS/Systick.c`: Direct writes to Cortex-M `STK_REG` (`0xE000E010`) and `OS_SCB_REG` (`0xE000ED00`).
- `RTOS/Scheduler.c` assembly paths: `OS_SVC_Call` (`svc #imm`) and `PendSV_Handler` (`stmdb`/`ldmia`/`vstmdbeq`/`vldmiaeq`).

## Defensive Code Justification

- **`default:` branches in `switch` statements** (MISRA C:2012 Rule 16.4): Present in `OS_SVC_Call`, `OS_SVC`, `Os_IncrementCounter_Internal`, and `Os_ExecuteExpiryPoint` to fail safely with `E_OS_NOFUNC` or no-op on corrupted enum values.
- **Unreachable `for (;;)` after `ShutdownOS()`** (after `TerminateTask` / `ChainTask` / `OS_LaunchFirstTask`): Required to prevent returning into corrupted stack frames if a fault occurs.
