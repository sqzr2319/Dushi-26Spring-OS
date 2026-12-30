# Lab1: Xv6 and Unix utilities 实验报告

## 一、各功能点实现思路

### 1. sleep

实现步骤如下：

1. 检查命令行参数数量。若用户没有传入 tick 数，向标准错误输出 `usage: sleep ticks` 并以非零状态退出。
2. 使用 `atoi(argv[1])` 将字符串参数转换为整数。
3. 调用 `sleep(ticks)` 让当前进程睡眠指定 tick 数。
4. 睡眠结束后调用 `exit(0)`。

### 2. pingpong

由于 xv6 的 pipe 是单向通信机制，本实现创建了两个 pipe：

- `p2c`：父进程写，子进程读，用于发送 ping。
- `c2p`：子进程写，父进程读，用于发送 pong。

实现流程如下：

1. 调用两次 `pipe` 创建两条管道。
2. 调用 `fork` 创建子进程。
3. 子进程关闭不需要的 `p2c` 写端和 `c2p` 读端，只保留 `p2c[0]` 与 `c2p[1]`。
4. 子进程从 `p2c[0]` 读取一个字节，读取成功后打印自己的 pid 和 `received ping`，再把该字节写入 `c2p[1]`。
5. 父进程关闭不需要的 `p2c` 读端和 `c2p` 写端，只保留 `p2c[1]` 与 `c2p[0]`。
6. 父进程向 `p2c[1]` 写入一个字节，然后从 `c2p[0]` 读取子进程返回的字节，读取成功后打印自己的 pid 和 `received pong`。
7. 父进程调用 `wait(0)` 等待子进程结束。

### 3. primes

整体结构如下：

1. 主进程创建初始 pipe。
2. 主进程 fork 出第一个筛选进程。
3. 主进程向初始 pipe 写入 2 到 35。
4. 筛选进程读取左侧 pipe 的第一个整数，将其作为素数打印。
5. 当前筛选进程创建新的右侧 pipe 并 fork 出下一阶段进程。
6. 当前进程继续从左侧读取数字，过滤掉当前素数的倍数，把剩余数字写入右侧 pipe。
7. 当左侧 pipe 读到 EOF 时，关闭相关文件描述符并 `wait` 下一阶段结束。

### 4. find

借鉴了 `user/ls.c` 中读取目录项的方式。核心逻辑如下：

1. 调用 `open(path, 0)` 打开路径。
2. 调用 `fstat` 获取路径对应 inode 的类型。
3. 如果是普通文件，则取路径的最后一段文件名，与目标名比较；相同则输出完整路径。
4. 如果是目录，则逐项读取 `struct dirent`。
5. 对每个有效目录项，将目录路径和目录项名拼接成新的路径。
6. 跳过 `.` 和 `..`，避免递归回到当前目录或父目录。
7. 对拼接出的新路径递归调用 `find`。

### 5. xargs

实现分为三个部分：

1. `main` 从标准输入逐字符读取，直到遇到换行符。
2. 每读完一行，就调用 `run` 运行一次命令。
3. `run` 复制基础参数，并调用 `split` 将该行内容拆成若干参数追加到 `argv`。

`split` 的实现方式是在原始行缓冲区中原地切分字符串：跳过空格和 tab，把每个 token 的首地址放入 `argv`，并把 token 后面的分隔符替换为 `\0`。

`run` 中使用 `fork` 和 `exec`：

1. 父进程 fork 出子进程。
2. 子进程调用 `exec(argv[0], argv)` 执行目标命令。
3. 如果 `exec` 返回，说明执行失败，打印错误并退出。
4. 父进程调用 `wait(0)`，等待当前行对应的命令结束后再处理下一行。

## 二、实验中遇到的问题

### 1. Makefile 修改

为了让 xv6 构建系统编译这些用户程序，并把它们加入文件系统镜像，需要在 `Makefile` 的 `UPROGS` 中加入：

```makefile
$U/_sleep\
$U/_pingpong\
$U/_primes\
$U/_find\
$U/_xargs\
```

### 2. Windows 换行导致脚本无法执行

在 WSL 中运行评分脚本时，曾出现：

```text
/usr/bin/env: 'python3\r': No such file or directory
```

原因是脚本文件使用了 Windows 的 CRLF 换行，Linux 会把 shebang 中的解释器名字识别成 `python3\r`。解决方法是把相关脚本转换为 LF 换行。

### 3. Python 3.13 移除 pipes 模块

评分框架中的 `gradelib.py` 使用了：

```python
from pipes import quote
```

但 Python 3.13 已移除 `pipes` 模块。解决方法是改为：

```python
from shlex import quote
```

两者在这里都用于 shell 命令展示，不影响评分逻辑。

### 4. primes 的递归写法触发编译警告

最初的 `primes` 实现采用直接递归调用 `sieve` 的形式，但当前编译器在 `-Werror` 下会把它识别为 `infinite-recursion`。为通过严格编译选项，最终改为循环式实现：子进程更新自己的输入 pipe 后进入下一轮循环，语义仍然是创建下一阶段筛子。

## 三、测试结果

使用 WSL 环境运行：

```sh
make grade
```

最终评分结果为：

```text
== Test sleep, no arguments == 
$ make qemu-gdb
sleep, no arguments: OK (17.0s) 
== Test sleep, returns == 
$ make qemu-gdb
sleep, returns: OK (2.1s) 
== Test sleep, makes syscall == 
$ make qemu-gdb
sleep, makes syscall: OK (2.0s) 
== Test pingpong == 
$ make qemu-gdb
pingpong: OK (1.8s) 
== Test primes == 
$ make qemu-gdb
primes: OK (2.1s) 
== Test find, in current directory == 
$ make qemu-gdb
find, in current directory: OK (2.1s) 
== Test find, recursive == 
$ make qemu-gdb
find, recursive: OK (2.3s) 
== Test xargs == 
$ make qemu-gdb
xargs: OK (2.3s) 
== Test time == 
time: OK 
Score: 100/100
```