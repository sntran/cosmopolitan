// Measures what a program of Cosmopolitan gets when a foreign program,
// such as cmd.exe, is between it and its cosmo grandparent (issue 1559).
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <cosmo.h>
#include "libc/dce.h"

static char me[1024], fwd[1024];

static double Now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}

static void Show(const char *what, const char *file) {
  char b[400];
  int fd = open(file, O_RDONLY);
  ssize_t n = fd == -1 ? 0 : read(fd, b, sizeof(b) - 1);
  close(fd);
  unlink(file);
  b[n > 0 ? n : 0] = 0;
  printf("%-58s [", what);
  for (char *p = b; *p; ++p) {
    if (*p == '\n') printf("|");
    else if (*p != '\r') putchar(*p);
  }
  printf("]\n");
}

static pid_t Start(const char *prog, const char *flag, const char *cmd, int out) {
  char *a[] = {(char *)prog, (char *)flag, (char *)cmd, 0};
  posix_spawn_file_actions_t fa;
  pid_t pid = -1;
  posix_spawn_file_actions_init(&fa);
  if (out != -1) posix_spawn_file_actions_adddup2(&fa, out, 1);
  int e = posix_spawnp(&pid, prog, &fa, 0, a, environ);
  posix_spawn_file_actions_destroy(&fa);
  if (e) printf("  %s: %s\n", prog, strerror(e));
  return e ? -1 : pid;
}

static int Wait(pid_t pid) {
  int ws = -1;
  if (pid != -1) waitpid(pid, &ws, 0);
  return ws;
}

// the parent writes, the shell runs CMD, and the parent writes again
static void Share(const char *what, const char *prog, const char *flag, const char *cmd) {
  int fd = open("p.out", O_RDWR | O_CREAT | O_TRUNC, 0644);
  write(fd, "first\n", 6);
  Wait(Start(prog, flag, cmd, fd));
  write(fd, "last\n", 5);
  close(fd);
  Show(what, "p.out");
}

static void Kill(const char *what, const char *cmd, int sig) {
  double t = Now();
  pid_t pid = Start("cmd.exe", "/c", cmd, -1);
  usleep(1500000);
  int rc = kill(pid, sig), err = rc ? errno : 0;
  int ws = Wait(pid);
  printf("%-58s kill %d errno %d, ends after %.1f s, status %#x\n", what, rc, err, Now() - t - 1.5, ws);
}

int main(int argc, char *argv[]) {
  char c[4096];
  setvbuf(stdout, 0, _IONBF, 0);
  if (argc > 2 && !strcmp(argv[1], "w")) {
    strlcpy(c, argv[2], sizeof(c));
    strlcat(c, "\n", sizeof(c));
    return write(1, c, strlen(c)) == -1;
  }
  if (argc > 3 && !strcmp(argv[1], "fd")) {
    ssize_t n = write(atoi(argv[2]), argv[3], strlen(argv[3]));
    printf("write %zd %s\n", n, n == -1 ? strerror(errno) : "");
    return 0;
  }
  if (argc > 2 && !strcmp(argv[1], "kill0")) {
    int rc = kill(atoi(argv[2]), 0);
    printf("kill(%s, 0) gives %d %s\n", argv[2], rc, rc ? strerror(errno) : "");
    return 0;
  }
  if (argc > 1 && !strcmp(argv[1], "r")) {
    ssize_t n = read(0, c, 5);
    printf("read %.*s\n", (int)n, c);
    return 0;
  }
  if (argc > 1 && !strcmp(argv[1], "ids")) {
    printf("%d of %d\n", getpid(), getppid());
    return 0;
  }
  if (argc > 2 && !strcmp(argv[1], "sleep")) {
    double t = Now();
    sleep(atoi(argv[2]));
    int fd = open("slept", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    snprintf(c, sizeof(c), "%.1f", Now() - t);
    write(fd, c, strlen(c));
    return 0;
  }
  strlcpy(fwd, GetProgramExecutableName(), sizeof(fwd));
  if (fwd[0] == '/' && fwd[2] == '/') fwd[0] = fwd[1], fwd[1] = ':';
  strlcpy(me, fwd, sizeof(me));
  for (char *p = me; *p; ++p) if (*p == '/') *p = '\\';
  const char *no = "set _COSMO_FDS_V2=&";
  if (!IsWindows()) no = "";

  printf("== one file, the parent writes before and after\n");
  snprintf(c, sizeof(c), "%s w second", me);
  Share("cmd: program", "cmd.exe", "/c", c);
  snprintf(c, sizeof(c), "%s %s w second", no, me);
  Share("cmd: program, all handles of the list refused", "cmd.exe", "/c", c);
  snprintf(c, sizeof(c), "%s w second& %s w third", me, me);
  Share("cmd: two programs", "cmd.exe", "/c", c);
  snprintf(c, sizeof(c), "%s %s w second& %s w third", no, me, me);
  Share("cmd: two programs, all handles of the list refused", "cmd.exe", "/c", c);
  Share("cmd: echo", "cmd.exe", "/c", "echo second");
  snprintf(c, sizeof(c), "echo second& %s w third", me);
  Share("cmd: echo and a program", "cmd.exe", "/c", c);
  snprintf(c, sizeof(c), "import subprocess;subprocess.run([r'%s','w','second'])", me);
  Share("python: program", "python.exe", "-c", c);
  snprintf(c, sizeof(c), "import subprocess;subprocess.run([r'%s','w','second'],close_fds=False)", me);
  Share("python: program, close_fds=False", "python.exe", "-c", c);

  printf("== a file that cmd.exe opens\n");
  snprintf(c, sizeof(c), "echo first>p.out& %s w second>>p.out", me);
  Wait(Start("cmd.exe", "/c", c, -1));
  Show("echo first>f & program>>f", "p.out");
  snprintf(c, sizeof(c), "(echo first& %s w second& %s w third& echo last)>p.out", me, me);
  Wait(Start("cmd.exe", "/c", c, -1));
  Show("(echo & program & program & echo)>f", "p.out");

  printf("== a pipe at the descriptor 5, as the job server of make\n");
  for (int i = 0; i < 2; ++i) {
    int p[2];
    char b[64] = {0};
    pipe2(p, O_CLOEXEC);
    dup2(p[1], 5);
    snprintf(c, sizeof(c), "%s %s fd 5 hello>p.out", i ? no : "", me);
    Wait(Start("cmd.exe", "/c", c, -1));
    close(5);
    close(p[1]);
    read(p[0], b, 63);
    close(p[0]);
    printf("  the pipe has \"%s\"\n", b);
    Show(i ? "all handles of the list refused" : "as it is", "p.out");
  }

  printf("== $(...) of a shell\n");
  snprintf(c, sizeof(c), "x=$('%s' w text); echo \"captured[$x]\" >p.out", fwd);
  Wait(Start("sh.exe", "-c", c, -1));
  Show("sh.exe of Git", "p.out");
  if (!access("busybox.exe", F_OK)) {
    char *a[] = {"busybox.exe", "sh", "-c", c, 0};
    pid_t pid;
    if (!posix_spawn(&pid, "./busybox.exe", 0, 0, a, environ)) Wait(pid);
    Show("busybox-w64", "p.out");
  }

  printf("== ids: parent %d\n", getpid());
  snprintf(c, sizeof(c), "(%s ids& %s ids)>p.out", me, me);
  pid_t pid = Start("cmd.exe", "/c", c, -1);
  Wait(pid);
  printf("  cmd.exe is %d\n", pid);
  Show("two programs", "p.out");

  printf("== kill() of the shell after 1.5 s\n");
  Kill("SIGTERM, cmd runs ping of 9 s", "ping -n 10 127.0.0.1 >nul", SIGTERM);
  Kill("SIGKILL, cmd runs ping of 9 s", "ping -n 10 127.0.0.1 >nul", SIGKILL);
  unlink("slept");
  snprintf(c, sizeof(c), "%s sleep 9", me);
  Kill("SIGTERM, cmd runs a program of 9 s", c, SIGTERM);
  sleep(1);
  Show("  the file of the program", "slept");
  snprintf(c, sizeof(c), "%s sleep 9& %s sleep 4", me, me);
  Kill("SIGTERM, cmd runs a program of 9 s and one of 4 s", c, SIGTERM);
  Kill("SIGCHLD, cmd runs ping of 4 s", "ping -n 5 127.0.0.1 >nul", SIGCHLD);
  {
    char *a[] = {"ping.exe", "-n", "10", "127.0.0.1", 0};
    double t = Now();
    int out = open("/dev/null", O_WRONLY);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, out, 1);
    if (!posix_spawnp(&pid, "ping.exe", &fa, 0, a, environ)) {
      usleep(1500000);
      int rc = kill(pid, SIGTERM);
      int ws = Wait(pid);
      printf("%-58s kill %d, ends after %.1f s, status %#x\n", "SIGTERM, a foreign child: ping of 9 s", rc, Now() - t - 1.5, ws);
    }
  }
  return 0;
}
