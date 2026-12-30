#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

void
sieve(int left)
{
  int prime;
  int n;
  int right[2];

  // 每一轮代表一个筛选阶段：读到的第一个数一定是当前阶段的素数
  for(;;){
    if(read(left, &prime, sizeof(prime)) != sizeof(prime)){
      close(left);
      exit(0);
    }

    printf("prime %d\n", prime);

    if(pipe(right) < 0){
      fprintf(2, "primes: pipe failed\n");
      close(left);
      exit(1);
    }

    int pid = fork();
    if(pid < 0){
      fprintf(2, "primes: fork failed\n");
      close(left);
      close(right[0]);
      close(right[1]);
      exit(1);
    }

    if(pid == 0){
      // 子进程成为下一阶段筛子
      close(left);
      close(right[1]);
      left = right[0];
      continue;
    }

    close(right[0]);
    // 父进程过滤掉当前素数的倍数，把剩余数字送入右侧下一阶段
    while(read(left, &n, sizeof(n)) == sizeof(n)){
      if(n % prime != 0)
        write(right[1], &n, sizeof(n));
    }

    close(left);
    close(right[1]);
    wait(0);
    exit(0);
  }
}

int
main(int argc, char *argv[])
{
  int p[2];
  int i;

  if(pipe(p) < 0){
    fprintf(2, "primes: pipe failed\n");
    exit(1);
  }

  int pid = fork();
  if(pid < 0){
    fprintf(2, "primes: fork failed\n");
    exit(1);
  }

  if(pid == 0){
    close(p[1]);
    sieve(p[0]);
  }

  close(p[0]);
  // lab 要求只筛选 2 到 35
  for(i = 2; i <= 35; i++)
    write(p[1], &i, sizeof(i));
  close(p[1]);

  wait(0);
  exit(0);
}
