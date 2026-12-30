#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/param.h"

#define MAXLINE 512

int
split(char *line, char **argv, int argc)
{
  char *p = line;

  // 在原缓冲区内把一行切成若干参数，用 '\0' 结束每个 token
  while(*p != 0){
    while(*p == ' ' || *p == '\t')
      p++;
    if(*p == 0)
      break;

    if(argc >= MAXARG - 1){
      fprintf(2, "xargs: too many arguments\n");
      return -1;
    }

    argv[argc++] = p;
    while(*p != 0 && *p != ' ' && *p != '\t')
      p++;
    if(*p != 0)
      *p++ = 0;
  }

  argv[argc] = 0;
  return argc;
}

void
run(char **base, int base_argc, char *line)
{
  char *argv[MAXARG];
  int i;

  // 先复制 xargs 自身收到的基础命令，再把标准输入中的一行追加到 argv
  for(i = 0; i < base_argc; i++)
    argv[i] = base[i];

  if(split(line, argv, base_argc) < 0)
    exit(1);

  int pid = fork();
  if(pid < 0){
    fprintf(2, "xargs: fork failed\n");
    exit(1);
  }

  if(pid == 0){
    // 子进程执行目标命令；父进程等待后再处理下一行输入
    exec(argv[0], argv);
    fprintf(2, "xargs: exec %s failed\n", argv[0]);
    exit(1);
  }

  wait(0);
}

int
main(int argc, char *argv[])
{
  char line[MAXLINE];
  int n = 0;
  char ch;

  if(argc < 2){
    fprintf(2, "usage: xargs command [args...]\n");
    exit(1);
  }

  while(read(0, &ch, 1) == 1){
    if(ch == '\n'){
      // 每读完一行就运行一次命令
      line[n] = 0;
      run(&argv[1], argc - 1, line);
      n = 0;
    } else if(n < sizeof(line) - 1){
      line[n++] = ch;
    }
  }

  if(n > 0){
    line[n] = 0;
    run(&argv[1], argc - 1, line);
  }

  exit(0);
}
