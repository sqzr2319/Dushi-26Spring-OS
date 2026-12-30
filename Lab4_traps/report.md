# Lab4 traps 实验报告

## 一、RISC-V assembly

见 `answers-traps.txt`。

## 二、Backtrace

backtrace 的核心是沿着内核栈中的 frame pointer 链向上回溯。xv6 编译时启用了 `-fno-omit-frame-pointer`，因此每个栈帧会维护上一层栈帧指针和返回地址。根据 guidance 的提示，当前 frame pointer 保存在 RISC-V 的 `s0` 寄存器中。

在 `kernel/riscv.h` 中新增了 `r_fp()`，用内联汇编读取 `s0`。在 `kernel/printf.c` 中实现 `backtrace()`：先读取当前 `fp`，再用 `PGROUNDUP(fp)` 得到当前内核栈页顶部，只要 `fp` 仍在这一页内，就打印 `fp - 8` 处保存的返回地址，并把 `fp` 更新为 `fp - 16` 处保存的上一层 frame pointer。

按照实验要求，在 `sys_sleep()` 开头调用 `backtrace()`，这样运行 `bttest` 时会输出从 `sys_sleep`、`syscall` 到 `usertrap` 的调用链。同时在 `panic()` 中也调用 `backtrace()`，用于内核崩溃时直接看到调用路径。

## 三、Alarm 系统调用

### 1. 系统调用接口

实验要求新增两个系统调用：

- `sigalarm(interval, handler)`：注册周期 alarm。进程每运行 `interval` 个 timer tick 后，内核让它进入用户提供的 `handler`。
- `sigreturn()`：用户 handler 执行完成后调用，用于恢复被 alarm 打断前的用户寄存器现场。

为此，在 `kernel/syscall.h` 中分配 `SYS_sigalarm` 和 `SYS_sigreturn` 编号，在 `kernel/syscall.c` 中加入系统调用表项，在 `user/user.h` 中声明用户接口，并在 `user/usys.pl` 中生成用户态系统调用 stub。`Makefile` 中也加入 `_alarmtest`，确保 traps lab 构建时把测试程序放进文件系统镜像。

### 2. 进程状态设计

alarm 是进程私有状态，因此我在 `struct proc` 中新增以下字段：

- `alarm_interval`：用户设置的 alarm 周期。
- `alarm_ticks`：当前周期内已经累计的 tick 数。
- `alarm_handler`：用户态 handler 地址。
- `alarm_active`：标记 handler 是否正在执行，防止 handler 未返回时再次进入。
- `alarm_trapframe`：保存被 timer interrupt 打断时的完整用户寄存器现场。

在 `allocproc()` 和 `freeproc()` 中初始化这些字段，避免新进程或回收后的进程继承脏状态。`fork()` 中复制父进程的 alarm 配置和保存区，使子进程具备一致的进程状态。

### 3. timer trap 中触发 handler

用户进程发生 timer interrupt 后会进入 `usertrap()`。当 `which_dev == 2` 时说明当前 trap 来自时钟中断。此时若进程设置了 `alarm_interval` 且没有正在执行 handler，就累加 `alarm_ticks`。当计数达到周期后，内核将：

1. 清零 `alarm_ticks`，开始下一周期；
2. 设置 `alarm_active = 1`，禁止 alarm 重入；
3. 把当前 `trapframe` 复制到 `alarm_trapframe`；
4. 将当前 `trapframe->epc` 改为 `alarm_handler`。

这样 `usertrapret()` 返回用户态时，硬件恢复寄存器并跳转到用户 handler，而不是回到原本被中断的指令位置。

### 4. sigreturn 恢复现场

用户 handler 结束时调用 `sigreturn()`。由于 handler 执行期间会修改通用寄存器，如果不恢复现场，原用户程序会在寄存器被破坏的状态下继续运行，`alarmtest` 的 test1/test3 就会失败。

`sys_sigreturn()` 会把 `alarm_trapframe` 整体复制回当前 `trapframe`，并清除 `alarm_active`，允许后续 alarm 再次触发。特别地，系统调用返回值通常会写入 `a0`，这会覆盖用户被打断时的 `a0`。因此实现中先保存 `alarm_trapframe.a0`，恢复 trapframe 后把它作为 `sys_sigreturn()` 的返回值，让 syscall 框架最终写回的仍是原来的 `a0`。

## 四、实验中遇到的问题

在完整运行 `usertests -q` 时，`textwrite` 会检查写地址 0 是否触发异常。当前用户程序链接结果把地址 0 所在页映射为可写，会导致该测试失败。为了保持改动范围较小，我在 `exec()` 完成用户程序装载后查找地址 0 对应的 PTE，并清除 `PTE_W`。这样用户程序仍从地址 0 开始执行，但写代码页会触发 store page fault，符合测试预期。

## 五、测试结果

和 lab1 一样，为了兼容 Python 3.13 将 `gradelib.py` 中的 `pipes.quote` 替换为了 `shlex.quote`。随后使用 WSL 环境运行：

```sh
make grade
```

最终结果为：

```text
== Test answers-traps.txt == answers-traps.txt: OK 
== Test backtrace test == 
$ make qemu-gdb
backtrace test: OK (17.1s) 
== Test running alarmtest == 
$ make qemu-gdb
(3.2s) 
== Test   alarmtest: test0 == 
  alarmtest: test0: OK 
== Test   alarmtest: test1 == 
  alarmtest: test1: OK 
== Test   alarmtest: test2 == 
  alarmtest: test2: OK 
== Test   alarmtest: test3 == 
  alarmtest: test3: OK 
== Test usertests == 
$ make qemu-gdb
usertests: OK (96.9s) 
== Test time == 
time: OK 
Score: 95/95
```
