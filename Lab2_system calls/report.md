# Lab2: System Calls 实验报告

## 一、Using gdb

见 `answers-syscall.txt`。

## 二、System call tracing

### 1. 添加用户态系统调用入口

`trace` 的作用是让用户程序设置一个系统调用追踪掩码。实验提供的 `user/trace.c` 会先调用 `trace(mask)`，再通过 `exec()` 执行目标程序。因此，首先需要让用户态程序能够成功调用 `trace()`。

实现时在 `user/user.h` 中加入：

```c
int trace(int);
```

然后在 `user/usys.pl` 中加入：

```perl
entry("trace");
```

`usys.pl` 会在编译时生成对应的用户态汇编 stub。这个 stub 会把 `SYS_trace` 放入 `a7` 寄存器，然后执行 `ecall` 进入内核。

同时，在 `kernel/syscall.h` 中为 `trace` 分配系统调用号：

```c
#define SYS_trace 22
```

最后，在 `Makefile` 的 `UPROGS` 中加入 `$U/_trace`，保证 `trace` 用户程序被编译进 xv6 文件系统镜像。

### 2. 在进程结构中保存 trace mask

`trace` 的追踪状态应该只影响调用它的进程，以及之后由该进程创建的子进程，而不应该影响系统中的其他进程。因此，追踪掩码需要保存在 `struct proc` 中。在 `kernel/proc.h` 中为进程结构增加字段：

```c
int tracemask;
```

这个字段按位记录需要追踪的系统调用，即 `tracemask` 的第 `n` 位为 1 表示编号为 `n` 的系统调用需要被打印出来。

在 `kernel/sysproc.c` 中实现 `sys_trace()` 时，通过 `argint(0, &mask)` 读取用户传入的 mask，然后保存到当前进程：

```c
myproc()->tracemask = mask;
```

这样 trace 的状态就成为进程私有状态。

### 3. fork 时继承 trace mask

实验要求 trace 对调用进程之后 fork 出来的子进程也生效。xv6 的 `fork()` 会复制父进程的用户内存、trapframe、打开文件和当前目录等信息，因此在 `kernel/proc.c` 的 `fork()` 中额外复制 trace mask：

```c
np->tracemask = p->tracemask;
```

这样，如果父进程已经调用过 `trace(mask)`，它之后创建的子进程会自动继承相同的追踪规则。这个实现也保证了 trace 不会影响调用 `trace()` 之前已经存在的其他进程。

### 4. 在系统调用返回前打印追踪信息

trace 输出需要包含进程 pid、系统调用名称和返回值。返回值只有在系统调用处理函数执行完之后才会写入 `p->trapframe->a0`，所以打印逻辑必须放在系统调用执行之后：

```c
p->trapframe->a0 = syscalls[num]();
```

为了能根据系统调用号打印名称，在 `kernel/syscall.c` 中增加了 `syscall_names[]` 数组。它和 `syscalls[]` 一样，使用系统调用号作为下标。

打印前先判断当前系统调用号在 `tracemask` 中对应的 bit 是否为 1：

```c
if((p->tracemask & (1 << num)) != 0 && syscall_names[num])
  printf("%d: syscall %s -> %d\n", p->pid, syscall_names[num], p->trapframe->a0);
```

这样就能实现如下效果：

- `trace 32 grep hello README` 只追踪 `read`
- `trace 2147483647 grep hello README` 追踪几乎所有系统调用
- 未调用 `trace()` 的普通程序不会产生追踪输出
- 由已追踪进程 fork 出来的子进程也会继续输出追踪信息

## 三、Sysinfo

### 1. 添加用户态系统调用入口

`sysinfo` 的作用是把当前系统状态填入用户传入的 `struct sysinfo` 中。结构体定义已经在 `kernel/sysinfo.h` 中提供：

```c
struct sysinfo {
  uint64 freemem;
  uint64 nproc;
};
```

为了让用户态测试程序 `user/sysinfotest.c` 能调用该系统调用，在 `user/user.h` 中先前置声明结构体，再声明函数：

```c
struct sysinfo;
int sysinfo(struct sysinfo *);
```

然后在 `user/usys.pl` 中加入：

```perl
entry("sysinfo");
```

同时，在 `kernel/syscall.h` 中分配系统调用号：

```c
#define SYS_sysinfo 23
```

并在 `kernel/syscall.c` 的 `syscalls[]` 中注册 `sys_sysinfo`，让内核能根据 `SYS_sysinfo` 找到对应实现。

最后，在 `Makefile` 的 `UPROGS` 中加入 `$U/_sysinfotest`，用于编译并运行实验测试程序。

### 2. 统计空闲内存 freemem

xv6 的物理内存分配器维护了一个空闲页链表 `kmem.freelist`。链表上的每个节点都代表一个大小为 `PGSIZE` 的空闲物理页。

因此，空闲内存大小可以通过遍历空闲链表得到：

```c
for(r = kmem.freelist; r; r = r->next)
  n += PGSIZE;
```

由于 `kmem.freelist` 可能被 `kalloc()` 或 `kfree()` 修改，遍历时必须持有 `kmem.lock`。在 `kernel/kalloc.c` 中新增 `freemem()` 函数，专门负责统计空闲物理内存字节数，并在 `kernel/defs.h` 中声明该函数，供 `sys_sysinfo()` 调用。

### 3. 统计进程数量 nproc

实验要求 `nproc` 统计所有状态不是 `UNUSED` 的进程。xv6 的进程都保存在全局进程表：

```c
struct proc proc[NPROC];
```

在 `kernel/proc.c` 中新增 `nproc()` 函数，遍历整个进程表。对每个进程槽位，先获取 `p->lock`，再判断：

```c
if(p->state != UNUSED)
  n++;
```

这样会统计所有已经被分配的进程，包括 `USED`、`SLEEPING`、`RUNNABLE`、`RUNNING` 和 `ZOMBIE` 等状态，符合实验对 `nproc` 的定义。

### 4. 使用 copyout 返回结果

`sysinfo()` 的参数是用户空间地址，内核不能直接把它当作普通指针写入。正确做法是先在内核中构造临时的 `struct sysinfo`：

```c
struct sysinfo info;
info.freemem = freemem();
info.nproc = nproc();
```

然后使用 `copyout()` 把结果复制到当前进程的用户页表中：

```c
copyout(p->pagetable, addr, (char *)&info, sizeof(info))
```

如果用户传入的是非法地址，`copyout()` 会返回失败，`sys_sysinfo()` 随即返回 `-1`。这样既能正确完成正常数据传递，也能通过 `sysinfotest` 中对非法指针的测试。

## 四、测试结果

和 lab1 一样，为了兼容 Python 3.13 将 `gradelib.py` 中的 `pipes.quote` 替换为了 `shlex.quote`。随后使用 WSL 环境运行：

```sh
make grade
```

最终评分结果为：

```
== Test answers-syscall.txt == answers-syscall.txt: OK 
== Test trace 32 grep == 
$ make qemu-gdb
trace 32 grep: OK (13.9s) 
== Test trace all grep == 
$ make qemu-gdb
trace all grep: OK (2.0s) 
== Test trace nothing == 
$ make qemu-gdb
trace nothing: OK (2.0s) 
== Test trace children == 
$ make qemu-gdb
trace children: OK (21.8s) 
== Test sysinfotest == 
$ make qemu-gdb
sysinfotest: OK (4.3s) 
== Test time == 
time: OK 
Score: 40/40
```
