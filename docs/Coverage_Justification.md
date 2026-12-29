# Coverage Justification — MyRTOS

## Measured Host Unit Test Coverage (`gcov -b`)

| Module | Line Coverage | Branches Executed | Branches Taken ≥ 1 | Notes |
| :--- | :--- | :--- | :--- | :--- |
| `RTOS/MyRtos_FIFO.c` | **97.30%** (36/37) | **100.00%** (40/40) | **75.00%** (30/40) | Remaining untaken sub-conditions are compound defensive `NULL` pointer checks on internal pointers (`fifo->base == NULL_PTR`, `fifo->head == NULL_PTR`, `fifo->tail == NULL_PTR`) after valid `FIFO_init()`. |

## Host vs. Target Coverage Scope

The following modules contain ARM Cortex-M assembly or hardware register accesses and are verified on target hardware (STM32F401CCU6 / Cortex-M3) rather than x86_64 host:

- `RTOS/Cortexmx_OsPorting.c`: `SVC_Handler`, `OS_LaunchFirstTask`, `SysTick_Handler`, `HW_Init`, fault traps (`HardFault_Handler`, `MemManage_Handler`, `BusFault_Handler`, `UsageFault_Handler`).
- `RTOS/Systick.c`: Direct writes to Cortex-M `STK_REG` (`0xE000E010`) and `OS_SCB_REG` (`0xE000ED00`).
- `RTOS/Scheduler.c` assembly paths: `OS_SVC_Call` (`svc #imm`) and `PendSV_Handler` (`stmdb`/`ldmia`/`vstmdbeq`/`vldmiaeq`).

## Defensive Code Justification

- **`default:` branches in `switch` statements** (MISRA C:2012 Rule 16.4): Present in `OS_SVC_Call`, `OS_SVC`, `Os_IncrementCounter_Internal`, and `Os_ExecuteExpiryPoint` to fail safely with `E_OS_NOFUNC` or no-op on corrupted enum values.
- **Unreachable `for (;;)` after `ShutdownOS()`** (after `TerminateTask` / `ChainTask` / `OS_LaunchFirstTask`): Required to prevent returning into corrupted stack frames if a fault occurs.
