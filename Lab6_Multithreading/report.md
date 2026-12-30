# Lab6 Multithreading 实验报告

## 一、Uthread: switching between threads

### 1. 上下文结构设计

在 `struct thread` 中增加了一个 `struct context` 字段，用来保存线程切换时必须保留的寄存器：

- `ra`：返回地址。第一次切换到新线程时，将 `ra` 设置为线程函数入口，`ret` 后即可开始执行该函数。
- `sp`：栈指针。每个线程都有自己的 `stack[STACK_SIZE]`，切换时必须恢复对应线程的栈。
- `s0` 到 `s11`：RISC-V 的 callee-saved 寄存器。按照调用约定，函数调用返回后这些寄存器应保持不变，因此线程切换时需要保存和恢复。

临时寄存器和参数寄存器不需要保存，因为主动调用 `thread_yield()` 时，它们属于 caller-saved 寄存器，调用者不能假设它们在函数调用后仍然保持原值。

### 2. 线程创建实现

`thread_create()` 的实现思路是：

1. 在线程数组中找到一个 `FREE` 状态的槽位。
2. 将该线程状态设置为 `RUNNABLE`，表示调度器可以选择它运行。
3. 初始化该线程的上下文：
   - `context.ra = func`，使第一次切换到该线程后从线程函数入口开始执行。
   - `context.sp = t->stack + STACK_SIZE`，使线程使用自己的独立栈，并从栈顶向低地址增长。

这样，新线程第一次被 `thread_switch()` 恢复上下文后，汇编中的 `ret` 会跳转到 `func`，线程函数开始执行。

### 3. 调度与切换实现

`thread_schedule()` 从当前线程的下一个槽位开始循环查找 `RUNNABLE` 线程，找到后执行：

1. 将目标线程状态设置为 `RUNNING`。
2. 保存旧的 `current_thread` 指针。
3. 更新全局 `current_thread` 为目标线程。
4. 调用 `thread_switch(&old->context, &new->context)`。

`thread_switch` 在 `user/uthread_switch.S` 中完成底层寄存器保存和恢复：

1. 将当前线程的 `ra`、`sp`、`s0` 到 `s11` 保存到第一个参数 `old context` 中。
2. 从第二个参数 `new context` 中加载同一组寄存器。
3. 执行 `ret`。此时 `ra` 已经属于新线程，所以会回到新线程上一次让出 CPU 的位置；如果是第一次运行，则会跳到线程函数入口。

该设计与 xv6 内核中的 `swtch.S` 思路一致，只是这里运行在用户态，并服务于用户级线程库。

## 二、Using threads

简答题答案见 `answers-thread.txt`。

### 1. 锁粒度选择

采用每个 bucket 一把锁：

```c
pthread_mutex_t locks[NBUCKET];
```

这样做的效果是：

- 同一个桶内的链表读写互斥，保证正确性。
- 不同桶之间互不影响，多个线程访问不同 bucket 时仍可并行执行。

由于哈希函数是 `key % NBUCKET`，每次 `put()` 或 `get()` 都能确定唯一的桶锁。

### 2. put 的实现思路

`put()` 的流程如下：

1. 通过 `key % NBUCKET` 找到目标桶。
2. 提前分配一个新节点，减少持锁期间的工作量。
3. 加目标桶的 mutex。
4. 在该桶链表中查找 key。
5. 如果 key 已存在，更新 value，并释放预分配的新节点。
6. 如果 key 不存在，将新节点插入到链表头。
7. 释放目标桶的 mutex。

这样可以保证检查 key 是否存在和插入新节点这两个操作是一个原子临界区，不会被其他线程交错破坏。

### 3. get 的实现思路

`get()` 也使用对应桶的 mutex。虽然测试中 get 阶段发生在所有 put 完成之后，但从哈希表接口本身看，`get()` 遍历链表时也应该避免与并发 `put()` 修改同一条链表发生冲突。

因此 `get()` 会：

1. 根据 key 找到 bucket。
2. 加对应 bucket 的锁。
3. 遍历链表查找 entry。
4. 解锁后返回结果。

### 4. 初始化

在创建工作线程之前，对所有 bucket 锁调用 `pthread_mutex_init()`。这样可以保证任何线程开始访问哈希表前，同步原语都已经处于有效状态。

## 四、Barrier

### 1. 状态变量含义

`struct barrier` 中使用两个核心状态：

- `bstate.nthread`：当前轮已经到达 barrier 的线程数。
- `bstate.round`：当前 barrier 轮次。

### 2. 条件变量实现

`barrier()` 的实现流程如下：

1. 加 `barrier_mutex`，保护 `nthread` 和 `round`。
2. 保存当前轮次到局部变量 `my_round`。
3. 将 `bstate.nthread` 加一，表示当前线程已到达本轮 barrier。
4. 如果当前线程是最后一个到达的线程：
   - 将 `bstate.nthread` 清零，为下一轮做准备。
   - 将 `bstate.round` 加一，表示本轮结束。
   - 调用 `pthread_cond_broadcast()` 唤醒所有等待线程。
5. 如果不是最后一个到达的线程：
   - 在 `while (my_round == bstate.round)` 中调用 `pthread_cond_wait()`。
   - `pthread_cond_wait()` 会在睡眠时释放 mutex，被唤醒后重新获得 mutex。
   - 使用 `while` 而不是 `if` 可以处理虚假唤醒，也能确保线程只有在轮次真正推进后才离开。
6. 解锁并返回。

这个实现可以支持连续多轮 barrier 调用，因为每轮结束时都会清零到达计数并推进轮次。

## 五、测试结果

和 lab1 一样，为了兼容 Python 3.13 将 `gradelib.py` 中的 `pipes.quote` 替换为了 `shlex.quote`。随后使用 WSL 环境运行：

```sh
make grade
```

最终结果为：

```
== Test uthread == make[1]: Warning: File 'user/initcode.d' has modification time 0.61 s in the future
make[1]: warning:  Clock skew detected.  Your build may be incomplete.

$ make qemu-gdb
uthread: OK (16.3s) 
== Test answers-thread.txt == answers-thread.txt: OK 
== Test ph_safe == make[1]: Entering directory '/mnt/c/Files/GitHub/Courses/Dushi-26Spring-OS/Lab6_Multithreading'
gcc -o ph -g -O2 -DSOL_THREAD -DLAB_THREAD notxv6/ph.c -pthread
make[1]: Leaving directory '/mnt/c/Files/GitHub/Courses/Dushi-26Spring-OS/Lab6_Multithreading'
ph_safe: OK (23.4s) 
== Test ph_fast == make[1]: Entering directory '/mnt/c/Files/GitHub/Courses/Dushi-26Spring-OS/Lab6_Multithreading'
make[1]: 'ph' is up to date.
make[1]: Leaving directory '/mnt/c/Files/GitHub/Courses/Dushi-26Spring-OS/Lab6_Multithreading'
ph_fast: OK (46.4s) 
== Test barrier == make[1]: Entering directory '/mnt/c/Files/GitHub/Courses/Dushi-26Spring-OS/Lab6_Multithreading'
gcc -o barrier -g -O2 -DSOL_THREAD -DLAB_THREAD notxv6/barrier.c -pthread
make[1]: Leaving directory '/mnt/c/Files/GitHub/Courses/Dushi-26Spring-OS/Lab6_Multithreading'
barrier: OK (6.8s) 
== Test time == 
time: OK 
Score: 60/60
```
