// Checks of the fixes of PATCHES.md that a C program can see. Each check
// prints one line, and the exit status is the number of the checks that
// fail. A check that does not apply to the system prints SKIP.
//
//   cosmocc -mcosmo -Os -o fixes.com tool/cosmocc/check/fixes.c
//   ./fixes.com
//
// The long check of C75 runs alone, for 75 minutes:
//
//   ./fixes.com long
#include <cosmo.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <spawn.h>
#include <stdatomic.h>
#include <stdio.h>
#include <signal.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "libc/calls/pledge.h"
#include "libc/calls/syscall-sysv.internal.h"
#include "libc/dce.h"
#include "libc/intrin/maps.h"
#include "libc/nt/accounting.h"
#include "libc/nt/enum/memflags.h"
#include "libc/nt/enum/pageflags.h"
#include "libc/nt/memory.h"
#include "libc/nt/process.h"
#include "libc/nt/runtime.h"
#include "libc/nt/synchronization.h"
#include "libc/proc/proc.h"

static int failures;

static void Check(const char *what, int ok) {
  printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
  failures += !ok;
}

static void Skip(const char *what, const char *why) {
  printf("SKIP: %s (%s)\n", what, why);
}

static long Millis(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
}

static long CpuMillis(void) {
  struct rusage ru;
  getrusage(RUSAGE_SELF, &ru);
  return (ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000L +
         (ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1000;
}

static struct sockaddr_in Loopback(void) {
  struct sockaddr_in sa = {0};
  sa.sin_family = AF_INET;
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return sa;
}

// A UDP socket on the loopback address, with a port of the system.
static int UdpSocket(struct sockaddr_in *sa) {
  socklen_t n = sizeof(*sa);
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  *sa = Loopback();
  if (fd == -1 || bind(fd, (void *)sa, sizeof(*sa)) || getsockname(fd, (void *)sa, &n)) {
    if (fd != -1) close(fd);
    return -1;
  }
  return fd;
}

// A connected pair of TCP sockets on the loopback address.
static int TcpPair(int fds[2]) {
  struct sockaddr_in sa = Loopback();
  socklen_t n = sizeof(sa);
  int l = socket(AF_INET, SOCK_STREAM, 0);
  fds[0] = fds[1] = -1;
  if (l == -1 || bind(l, (void *)&sa, sizeof(sa)) || listen(l, 1) ||
      getsockname(l, (void *)&sa, &n))
    goto fail;
  fds[0] = socket(AF_INET, SOCK_STREAM, 0);
  if (fds[0] == -1 || connect(fds[0], (void *)&sa, sizeof(sa))) goto fail;
  fds[1] = accept(l, 0, 0);
  if (fds[1] == -1) goto fail;
  close(l);
  return 0;
fail:
  if (l != -1) close(l);
  if (fds[0] != -1) close(fds[0]);
  return -1;
}

// The count of the sockets for the checks of many fds: 150, or less when
// the limit of the fds is low.
static int ManyCount(void) {
  struct rlimit rl;
  int n = 150;
  if (!getrlimit(RLIMIT_NOFILE, &rl) && rl.rlim_cur != RLIM_INFINITY &&
      rl.rlim_cur < (rlim_t)n + 32)
    n = rl.rlim_cur > 64 ? rl.rlim_cur - 32 : 32;
  return n;
}

// C61: select() of more than 128 fds. Windows gave E2BIG.
static void CheckSelectMany(void) {
  int n = ManyCount(), fds[150], made = 0, maxfd = -1, rc = -1, ok = 0;
  struct sockaddr_in last;
  if (n <= 128) {
    Skip("C61 select() of more than 128 fds", "the limit of the fds is low");
    return;
  }
  for (; made < n; ++made) {
    if ((fds[made] = UdpSocket(&last)) == -1) break;
    if (fds[made] > maxfd) maxfd = fds[made];
  }
  if (made == n && maxfd < FD_SETSIZE) {
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    sendto(s, "x", 1, 0, (void *)&last, sizeof(last));
    struct timeval tv = {2, 0};
    fd_set rd;
    FD_ZERO(&rd);
    for (int i = 0; i < n; ++i) FD_SET(fds[i], &rd);
    rc = select(maxfd + 1, &rd, 0, 0, &tv);
    ok = rc == 1 && FD_ISSET(fds[n - 1], &rd);
    close(s);
  }
  printf("  %d sockets, the highest fd %d, select() gives %d (%s)\n", made, maxfd, rc,
         rc == -1 ? strerror(errno) : "no error");
  Check("C61 select() of more than 128 fds finds the one datagram", ok);
  while (made--) close(fds[made]);
}

// C78: select() and pselect() of an fd above FD_SETSIZE (1024), with sets
// of more than one fd_set, as the sets of _DARWIN_UNLIMITED_SELECT on
// macOS. The libc refused nfds above FD_SETSIZE with EINVAL on each
// system. Windows keeps that limit.
static void CheckSelectLarge(void) {
  enum { kFd = 1100, kWords = (kFd + 64) / 64 };
  unsigned long rd[kWords];
  struct sockaddr_in sa;
  struct rlimit rl;
  int fd, s = -1, rc1 = -1, rc2 = -1, ok1 = 0, ok2 = 0;
  if (IsWindows()) {
    Skip("C78 select() of an fd above FD_SETSIZE", "Windows keeps the limit of FD_SETSIZE");
    return;
  }
  if (!getrlimit(RLIMIT_NOFILE, &rl) && rl.rlim_cur != RLIM_INFINITY &&
      rl.rlim_cur <= kFd) {
    rl.rlim_cur = rl.rlim_max == RLIM_INFINITY || rl.rlim_max > kFd + 100
                      ? kFd + 100
                      : rl.rlim_max;
    setrlimit(RLIMIT_NOFILE, &rl);
  }
  if ((fd = UdpSocket(&sa)) == -1 || dup2(fd, kFd) != kFd) {
    if (fd != -1) close(fd);
    Skip("C78 select() of an fd above FD_SETSIZE", "the limit of the fds is low");
    return;
  }
  close(fd);
  if ((s = socket(AF_INET, SOCK_DGRAM, 0)) != -1 &&
      sendto(s, "x", 1, 0, (void *)&sa, sizeof(sa)) == 1) {
    struct timeval tv = {2, 0};
    memset(rd, 0, sizeof(rd));
    rd[kFd / 64] = 1ul << (kFd % 64);
    rc1 = select(kFd + 1, (fd_set *)rd, 0, 0, &tv);
    ok1 = rc1 == 1 && (rd[kFd / 64] >> (kFd % 64) & 1);
    // pselect() with a mask: on Linux, a separate path of the libc.
    struct timespec ts = {2, 0};
    sigset_t mask;
    sigemptyset(&mask);
    memset(rd, 0, sizeof(rd));
    rd[kFd / 64] = 1ul << (kFd % 64);
    rc2 = pselect(kFd + 1, (fd_set *)rd, 0, 0, &ts, &mask);
    ok2 = rc2 == 1 && (rd[kFd / 64] >> (kFd % 64) & 1);
  }
  printf("  fd %d, select() gives %d, pselect() gives %d (%s)\n", kFd, rc1, rc2,
         rc1 == -1 || rc2 == -1 ? strerror(errno) : "no error");
  Check("C78 select() and pselect() of an fd above FD_SETSIZE find the datagram",
        ok1 && ok2);
  if (s != -1) close(s);
  close(kFd);
}

// C86: the arguments of a new process arrive as they are. Windows gives a
// process one command line, and a backslash before a quote came after it.
// The child is this program with these arguments. (No argument starts with
// a drive, for example c:\, because the libc gives such a path as /c/.)
static char *const kArguments[] = {
    "arguments", "-DV=\\\"1\\\"", "a\\\"b c\\\"", "\\\\\"", "\"a\" b", "d\\d e\\", "", 0};

static int SameArguments(char *argv[]) {
  int i;
  for (i = 0; kArguments[i]; ++i)
    if (!argv[i + 1] || strcmp(argv[i + 1], kArguments[i])) {
      printf("  the argument [%s] arrived as [%s]\n", kArguments[i], argv[i + 1]);
      return 0;
    }
  return !argv[i + 1];
}

static void CheckArguments(void) {
  const char *what = "C86 a backslash before a quote stays before it in an argument";
  char *argv[sizeof(kArguments) / sizeof(*kArguments) + 1] = {"fixes.com"};
  int pid, err, status = -1;
  if (!IsWindows()) {
    Skip(what, "only Windows has one command line");
    return;
  }
  memcpy(argv + 1, kArguments, sizeof(kArguments));
  if (!(err = posix_spawn(&pid, GetProgramExecutableName(), 0, 0, argv, environ)))
    waitpid(pid, &status, 0);
  printf("  posix_spawn() gives %d, and the status of the child is %d\n", err, status);
  Check(what, !err && WIFEXITED(status) && !WEXITSTATUS(status));
}

// C87: on Windows, execve() starts a new process. Only a parent with the
// libc of Cosmopolitan can take that process. Another parent, here
// cmd.exe, waits for the process that it started, so that process must
// wait and give the exit status of the new program. This check starts
// cmd.exe with the functions of Windows: with the fault, waitpid() can wait
// for a wrong handle for good.
static uint32_t RunWithCmd(const char *arg) {
  char line[1200], path[1024];
  char16_t line16[1200];
  uint32_t status = -1;
  struct NtStartupInfo si = {.cb = sizeof(si)};
  struct NtProcessInformation pi;
  strlcpy(path, GetProgramExecutableName(), sizeof(path));
  if (path[0] == '/' && path[2] == '/') path[0] = path[1], path[1] = ':';
  for (char *p = path; *p; ++p)
    if (*p == '/') *p = '\\';
  int n = snprintf(line, sizeof(line), "cmd /c %s %s", path, arg);
  for (int i = 0; i <= n; ++i) line16[i] = line[i];
  if (!CreateProcess(0, line16, 0, 0, false, 0, 0, 0, &si, &pi)) return -2;
  if (!WaitForSingleObject(pi.hProcess, 20000)) GetExitCodeProcess(pi.hProcess, &status);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return status;
}

static void CheckExecve(void) {
  const char *what = "C87 execve() waits for the program when cmd.exe is the parent";
  if (!IsWindows()) {
    Skip(what, "only Windows starts a new process");
    return;
  }
  uint32_t want = RunWithCmd("exit");
  long t0 = Millis();
  uint32_t got = RunWithCmd("execve");
  printf("  the status of cmd.exe is %#x after %ld ms, and %#x without execve()\n", got,
         Millis() - t0, want);
  Check(what, got == want && want && want < 0x10000);
}

// C62: poll() of 64 fds or more waits. Windows ended the wait at once and
// used a whole CPU until the timeout.
static void CheckPollWait(void) {
  int n = 70, fds[70], made = 0;
  struct pollfd pfd[70];
  struct sockaddr_in sa;
  for (; made < n; ++made) {
    if ((fds[made] = UdpSocket(&sa)) == -1) break;
    pfd[made].fd = fds[made];
    pfd[made].events = POLLIN;
    pfd[made].revents = 0;
  }
  long t0 = Millis(), c0 = CpuMillis();
  int rc = made == n ? poll(pfd, n, 500) : -1;
  long ms = Millis() - t0, cpu = CpuMillis() - c0;
  printf("  poll() of %d sockets for 500 ms: result %d, %ld ms, %ld ms of CPU\n", made, rc, ms,
         cpu);
  Check("C62 poll() of 70 sockets waits 500 ms with little CPU",
        rc == 0 && ms >= 400 && cpu < 250);
  while (made--) close(fds[made]);
}

// C63: an error or a hangup of a socket shows in writefds, when only
// writefds asks for the socket. Windows gave it only in readfds.
static void CheckSelectReset(void) {
  int p[2], rc = -1;
  if (TcpPair(p)) {
    Check("C63 a reset shows in writefds (no TCP pair)", 0);
    return;
  }
  struct linger lg = {1, 0};
  setsockopt(p[1], SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
  close(p[1]);  // a reset to p[0]
  usleep(100000);
  fd_set wr, rd;
  FD_ZERO(&wr);
  FD_ZERO(&rd);
  FD_SET(p[0], &wr);
  struct timeval tv = {2, 0};
  rc = select(p[0] + 1, &rd, &wr, 0, &tv);
  int in_wr = rc > 0 && FD_ISSET(p[0], &wr), in_rd = rc > 0 && FD_ISSET(p[0], &rd);
  printf("  select() gives %d, writefds %d, readfds %d\n", rc, in_wr, in_rd);
  Check("C63 a reset shows in writefds, and not in readfds that did not ask",
        rc == 1 && in_wr && !in_rd);
  close(p[0]);
}

// C68: rmdir() of a directory with a file fails at once. Windows waited
// about 2 s before it failed.
static void CheckRmdir(void) {
  char dir[64], file[80];
  snprintf(dir, sizeof(dir), "fixes-rmdir.%d", getpid());
  snprintf(file, sizeof(file), "%s/file", dir);
  int ok = !mkdir(dir, 0755);
  int fd = ok ? open(file, O_WRONLY | O_CREAT | O_TRUNC, 0644) : -1;
  ok = ok && fd != -1 && write(fd, "x", 1) == 1 && !close(fd);
  long t0 = Millis();
  int rc = ok ? rmdir(dir) : 0, err = errno;
  long ms = Millis() - t0;
  printf("  rmdir() of a directory with a file: %d (%s) in %ld ms\n", rc, strerror(err), ms);
  int done = !unlink(file) && !rmdir(dir);
  Check("C68 rmdir() of a directory with a file gives ENOTEMPTY in less than 500 ms",
        ok && rc == -1 && (err == ENOTEMPTY || err == EEXIST) && ms < 500 && done);
}

// C89: a path that ends with ".." or "." exists. With 5.1.0, mkdir() of
// it gave EILSEQ.
static void CheckMkdirDots(void) {
  char dir[64], path[80];
  int ok;
  snprintf(dir, sizeof(dir), "fixes-mkdir.%d", getpid());
  ok = !mkdir(dir, 0755);
  snprintf(path, sizeof(path), "%s/..", dir);
  ok = ok && mkdir(path, 0755) == -1 && errno == EEXIST;
  snprintf(path, sizeof(path), "%s/.", dir);
  ok = ok && mkdir(path, 0755) == -1 && errno == EEXIST;
  rmdir(dir);
  Check("C89 mkdir() of a path that ends with .. or . gives EEXIST", ok);
}

// C95: a thread waits for another one, and then destroys the mutex and
// uses its memory again. With 5.1.0, the first unlock of a mutex wrote a
// pointer into it after the release of the lock. The check looks at all
// the memory at the end, for at most 3 s.
struct Job {
  pthread_mutex_t mu;
  pthread_cond_t cv;
  int done;
};
static _Atomic(struct Job *) g_job;
static struct Job g_job_end;

static void *JobWorker(void *arg) {
  struct Job *job;
  while ((job = atomic_exchange(&g_job, 0)) != &g_job_end) {
    if (!job) {
      sched_yield();
      continue;
    }
    pthread_mutex_lock(&job->mu);
    job->done = 1;
    pthread_cond_signal(&job->cv);
    pthread_mutex_unlock(&job->mu);
  }
  return 0;
}

static void CheckUnlock(void) {
  enum { kJobs = 200000 };
  static struct Job junk;
  struct Job *jobs = calloc(kJobs, sizeof(*jobs));
  long t0 = Millis();
  int n = 0, bad = 0;
  pthread_t t;
  memset(&junk, 0x55, sizeof(junk));
  pthread_create(&t, 0, JobWorker, 0);
  for (; n < kJobs && Millis() - t0 < 3000; ++n) {
    struct Job *job = jobs + n;
    pthread_mutex_init(&job->mu, 0);
    pthread_cond_init(&job->cv, 0);
    pthread_mutex_lock(&job->mu);
    atomic_store(&g_job, job);
    while (!job->done) pthread_cond_wait(&job->cv, &job->mu);
    pthread_mutex_unlock(&job->mu);
    pthread_mutex_destroy(&job->mu);
    pthread_cond_destroy(&job->cv);
    memcpy(job, &junk, sizeof(junk));
  }
  atomic_store(&g_job, &g_job_end);
  pthread_join(t, 0);
  for (int i = 0; i < n; ++i) bad += !!memcmp(jobs + i, &junk, sizeof(junk));
  free(jobs);
  printf("  %d of %d destroyed mutexes got a write after the unlock\n", bad, n);
  Check("C95 no write to a mutex after its unlock", !bad);
}

// C94: the error of a connect() that does not wait, to a port with no
// listener. With 5.1.0, SO_ERROR had the number of the system on macOS, the
// BSDs and Windows.
static void CheckSocketError(void) {
  struct sockaddr_in sa = Loopback();
  socklen_t n = sizeof(sa), len = sizeof(int);
  int fd = socket(AF_INET, SOCK_STREAM, 0), err = -1;
  int ok = !bind(fd, (void *)&sa, sizeof(sa)) && !getsockname(fd, (void *)&sa, &n);
  close(fd);
  fd = socket(AF_INET, SOCK_STREAM, 0);
  ok = ok && fd != -1 && !fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == -1 && errno == EINPROGRESS) {
    struct pollfd p = {fd, POLLOUT};
    ok = ok && poll(&p, 1, 20000) == 1 &&
         !getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) && len == sizeof(err);
  } else {
    err = errno;
  }
  close(fd);
  printf("  SO_ERROR of a refused connection: %d (%s)\n", err, strerror(err));
  Check("C94 SO_ERROR gives ECONNREFUSED", ok && err == ECONNREFUSED);
}

// C98: the flags of Linux for posix_openpt(). With 5.1.0, FreeBSD gave EINVAL
// for O_NOCTTY, so openpty() failed there.
static void CheckOpenpt(void) {
  if (IsWindows()) {
    Skip("C98 posix_openpt(O_NOCTTY)", "not on Windows");
    return;
  }
  int fd = posix_openpt(O_RDWR | O_NOCTTY);
  if (fd == -1) printf("  posix_openpt(): %s\n", strerror(errno));
  Check("C98 posix_openpt(O_NOCTTY)", fd != -1);
  close(fd);
}

// C99: memory that the program gets from the system itself. With 5.1.0,
// read() and write() gave EFAULT for it.
static void CheckForeignMemory(void) {
  const size_t kSize = 65536;
  int fds[2];
  char *p;
  if (IsOpenbsd()) {
    Skip("C99 read() and write() of memory of the system", "not on OpenBSD");
    return;
  }
  if (IsWindows()) {
    p = VirtualAlloc(0, kSize, kNtMemReserve | kNtMemCommit, kNtPageReadwrite);
  } else {
    // MAP_PRIVATE | MAP_ANONYMOUS
    p = __sys_mmap(0, kSize, PROT_READ | PROT_WRITE, IsLinux() ? 0x22 : 0x1002, -1, 0, 0);
    if (p == MAP_FAILED) p = 0;
  }
  if (!p || pipe(fds)) {
    Check("C99 read() and write() of memory of the system", 0);
    return;
  }
  strcpy(p, "foreign");
  errno = 0;
  int ok = write(fds[1], p, 8) == 8 && read(fds[0], p + 8, 8) == 8 && !strcmp(p + 8, "foreign");
  if (!ok) printf("  write() or read(): %s\n", strerror(errno));
  Check("C99 read() and write() of memory of the system", ok);
  close(fds[0]);
  close(fds[1]);
}

// C100: a new file with a dot at the start of its name gets the Hidden
// attribute of Windows. With 5.1.0, it kept it after rename(), and then no
// program could write it again.
static void CheckHiddenFile(void) {
  const char *a = ".fixes.hidden", *b = "fixes.visible";
  int fd = -1, ok;
  if (!IsWindows()) {
    Skip("C100 the write of a file after its rename", "only on Windows");
    return;
  }
  ok = (fd = open(a, O_WRONLY | O_CREAT | O_TRUNC, 0644)) != -1 && !close(fd) && !rename(a, b);
  ok = ok && (fd = open(b, O_WRONLY | O_CREAT | O_TRUNC, 0644)) != -1 && !close(fd);
  if (!ok) printf("  %s\n", strerror(errno));
  unlink(a);
  unlink(b);
  Check("C100 the write of a file after its rename", ok);
}

// C102: PowerShell needs a console. With 5.1.0, a process with no console
// window started it with no console, and it stopped at once with status 0.
// CI has a console with no window.
static void CheckConsole(void) {
  char *args[] = {"powershell.exe", "-NoProfile", "-Command", "exit 37", 0};
  int err, ws = -1;
  pid_t pid;
  if (!IsWindows()) {
    Skip("C102 PowerShell runs with no console window", "only on Windows");
    return;
  }
  if ((err = posix_spawnp(&pid, args[0], 0, 0, args, environ))) {
    printf("  posix_spawnp(): %s\n", strerror(err));
  } else if (waitpid(pid, &ws, 0) == pid) {
    printf("  the wait status of PowerShell: %#x\n", ws);
  }
  // On Windows, the wait status of a native program is its exit code.
  Check("C102 PowerShell runs with no console window",
        ws == 37 || (WIFEXITED(ws) && WEXITSTATUS(ws) == 37));
}

// C103: the console of a program that execve() starts. Windows names the
// parent of the old process as the parent of the new one, and took the
// console from there. When the parent had no console, or was the first
// program of its console, the new program stopped with status 31.
//
// Each step is one process: "d" starts the next one with no console, "s"
// starts the next one, and "x" becomes the next one. The last one gives 42.
static int RunSteps(const char *steps) {
  int err, ws;
  pid_t pid;
  char *args[] = {"fixes.com", "steps", (char *)steps + 1, 0};
  if (!*steps) return 42;
  if (*steps == 'x') {
    execv(GetProgramExecutableName(), args);
    return 1;
  }
  if (*steps == 'd' && setsid() == -1) return 2;
  if ((err = posix_spawn(&pid, GetProgramExecutableName(), 0, 0, args, environ)))
    return 3;
  if (waitpid(pid, &ws, 0) != pid) return 4;
  if (WIFEXITED(ws)) return WEXITSTATUS(ws);
  printf("  the wait status of the step after \"%s\": %#x\n", steps, ws);
  return 5;
}

static void CheckConsoleOfExecve(void) {
  // The parent of the last program: a program with a console, one with no
  // console, and the first one of a console.
  static const char *const kSteps[] = {"ssx", "sdsx", "sdssx", "sdsssx", "sdxsx"};
  int status, ok = 1;
  if (!IsWindows()) {
    Skip("C103 execve() with a parent that has another console", "only on Windows");
    return;
  }
  for (int i = 0; i < sizeof(kSteps) / sizeof(*kSteps); ++i) {
    if ((status = RunSteps(kSteps[i])) != 42) {
      printf("  the steps %s: status %d\n", kSteps[i], status);
      ok = 0;
    }
  }
  Check("C103 execve() with a parent that has another console", ok);
}

// C104: waitpid() right after posix_spawn(). A worker thread of the libc
// closes the first handle of the child, and Windows gave its number to the
// semaphore of waitpid(), which then had no end. It occurred for about 5 of
// 100 processes that start their first child, on Windows on ARM64.
static atomic_int wait_status;

static void *SpawnMany(void *arg) {
  int status = 42;
  for (int i = 0; i < 60 && status == 42; ++i) status = RunSteps("ss");
  wait_status = status;
  return 0;
}

static void CheckFirstChild(void) {
  static const char what[] = "C104 waitpid() of the first child of a process ends";
  pthread_t t;
  int ms = 0;
  if (!IsWindows()) {
    Skip(what, "only on Windows");
    return;
  }
  if (pthread_create(&t, 0, SpawnMany, 0)) return Check(what, 0);
  for (; !wait_status && ms < 60000; ms += 10) usleep(10000);
  printf("  60 processes with a child: status %d after %d ms\n", wait_status, ms);
  if (wait_status) pthread_join(t, 0);
  Check(what, wait_status == 42);
}

// C105: a signal interrupts waitpid() of a child that still runs. The libc
// then did not look at this child again, and WNOHANG gave 0 with no end.
static pid_t wait_child;

static void OnWaitSignal(int sig) {
}

static void *WaitForChild(void *arg) {
  int ws;
  return (void *)(intptr_t)(waitpid(wait_child, &ws, 0) == -1 && errno == EINTR);
}

static pid_t SpawnExit(void) {
  // "exit" gives 42 after 300 ms.
  char *args[] = {"fixes.com", "exit", 0};
  pid_t pid;
  return posix_spawn(&pid, GetProgramExecutableName(), 0, 0, args, environ) ? -1 : pid;
}

static void CheckInterruptedWait(void) {
  static const char what[] = "C105 WNOHANG finds a child after an interrupted waitpid()";
  struct sigaction old, sa = {.sa_handler = OnWaitSignal};
  void *interrupted = 0;
  pthread_t t;
  pid_t other;
  int ws, ms = 0, rc = 0;
  char *args[] = {"fixes.com", "exit", "1500", 0};
  if (!IsWindows()) {
    Skip(what, "only on Windows");
    return;
  }
  sigaction(SIGUSR2, &sa, &old);
  if (posix_spawn(&wait_child, GetProgramExecutableName(), 0, 0, args, environ))
    return Check(what, 0);
  pthread_create(&t, 0, WaitForChild, 0);
  usleep(100000);
  // After the start of another child, the libc looks at its list again.
  other = SpawnExit();
  waitpid(other, &ws, 0);
  pthread_kill(t, SIGUSR2);
  pthread_join(t, &interrupted);
  for (; !rc && ms < 5000; ms += 50) {
    usleep(50000);
    rc = waitpid(wait_child, &ws, WNOHANG);
  }
  sigaction(SIGUSR2, &old, 0);
  printf("  interrupted %d, WNOHANG gives %s after %d ms\n", (int)(intptr_t)interrupted,
         rc == wait_child ? "the child" : "no child", ms);
  Check(what, interrupted && rc == wait_child);
}

// C107: a program whose grandparent is a program of Cosmopolitan. The libc
// tells its child in a variable which handles the child has. A program such
// as cmd.exe gives the variable on to its own child. With 5.1.0, that child
// always took these handles. After Start-Process of PowerShell it had none
// of them, so its descriptors had numbers that Windows could give to new
// handles. After "> FILE" of cmd.exe, its output did not go to the file.
#ifdef __aarch64__
#define C107_LOADER "ape-arm64.exe "
#else
#define C107_LOADER ""
#endif

// The last program: writes to its standard output, and the result to FILE.
static int WriteStdio(const char *file) {
  const char *result = write(1, "second\n", 7) == 7 ? "good" : "bad";
  int fd = open(file, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  return fd == -1 || write(fd, result, strlen(result)) == -1 || close(fd);
}

static void ReadText(const char *file, char text[64]) {
  int fd = open(file, O_RDONLY);
  ssize_t n = fd == -1 ? 0 : read(fd, text, 63);
  text[n > 0 ? n : 0] = 0;
  if (fd != -1) close(fd);
  unlink(file);
}

// Starts SHELL, with the descriptor OUT as its output.
static void RunShell(char *const shell[], int out) {
  int err, ws;
  pid_t pid;
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  if (out != -1) posix_spawn_file_actions_adddup2(&fa, out, 1);
  if ((err = posix_spawnp(&pid, shell[0], &fa, 0, shell, environ))) {
    printf("  posix_spawnp(%s): %s\n", shell[0], strerror(err));
  } else {
    waitpid(pid, &ws, 0);
  }
  posix_spawn_file_actions_destroy(&fa);
}

static void CheckGrandchild(void) {
  static const char kStart[] = "C107 the output of a program after Start-Process";
  static const char kFile[] = "C107 the output of a program after > FILE of cmd.exe";
  static const char kShared[] = "C107 cmd.exe and its program write to one file";
  static const char kPipe[] = "C107 the output of a program in $(...) of a shell";
  char self[PATH_MAX], text[64], command[PATH_MAX + 200];
  char *powershell[] = {"powershell.exe", "-NoProfile", "-Command", command, 0};
  char *cmd[] = {"cmd.exe", "/c", command, 0};
  int fd;
  if (!IsWindows()) {
    Skip(kStart, "only on Windows");
    Skip(kFile, "only on Windows");
    Skip(kShared, "only on Windows");
    Skip(kPipe, "only on Windows");
    return;
  }
  // /D/dir/fixes.com is D:\dir\fixes.com.
  strlcpy(self, GetProgramExecutableName(), sizeof(self));
  if (self[0] == '/' && self[1] && self[2] == '/') self[0] = self[1], self[1] = ':';
  for (char *p = self; *p; ++p) {
    if (*p == '/') *p = '\\';
  }

#ifdef __aarch64__
  snprintf(command, sizeof(command),
           "Start-Process -Wait -WindowStyle Hidden ape-arm64.exe '%s','stdio','fixes.result'", self);
#else
  snprintf(command, sizeof(command),
           "Start-Process -Wait -WindowStyle Hidden '%s' 'stdio','fixes.result'", self);
#endif
  RunShell(powershell, -1);
  ReadText("fixes.result", text);
  if (strcmp(text, "good")) printf("  the write is \"%s\"\n", text);
  Check(kStart, !strcmp(text, "good"));

  snprintf(command, sizeof(command), C107_LOADER "%s stdio fixes.result > fixes.out", self);
  RunShell(cmd, -1);
  unlink("fixes.result");
  ReadText("fixes.out", text);
  if (strcmp(text, "second\n")) printf("  the file has \"%s\"\n", text);
  Check(kFile, !strcmp(text, "second\n"));

  // The programs share the position in the file.
  snprintf(command, sizeof(command), C107_LOADER "%s stdio fixes.result", self);
  if ((fd = open("fixes.out", O_RDWR | O_CREAT | O_TRUNC, 0644)) != -1) {
    if (write(fd, "first\n", 6) == 6) RunShell(cmd, fd);
    if (write(fd, "third\n", 6) != 6) perror("write");
    close(fd);
  }
  unlink("fixes.result");
  ReadText("fixes.out", text);
  if (strcmp(text, "first\nsecond\nthird\n")) printf("  the file has \"%s\"\n", text);
  Check(kShared, !strcmp(text, "first\nsecond\nthird\n"));

  // The output of a program goes to the pipe of its shell, and not to the
  // output of the program that started the shell.
  char *sh[] = {"sh.exe", "-c", command, 0};
  if (!commandv(sh[0], command, sizeof(command))) {
    Skip(kPipe, "no sh.exe");
    return;
  }
  for (char *p = self; *p; ++p) {
    if (*p == '\\') *p = '/';
  }
  snprintf(command, sizeof(command),
           "PATH=.:$PATH; x=$(" C107_LOADER "'%s' stdio fixes.result); echo \"captured[$x]\" >fixes.out", self);
  RunShell(sh, -1);
  unlink("fixes.result");
  ReadText("fixes.out", text);
  if (strcmp(text, "captured[second]\n")) printf("  the shell has \"%s\"\n", text);
  Check(kPipe, !strcmp(text, "captured[second]\n"));
}

// C111: the process id of a program whose grandparent is a program of
// Cosmopolitan. The libc also gives its child the process id in a variable.
// With 5.1.0, each program that cmd.exe started got the id of cmd.exe.
//
// The last program: writes "PID PPID" to FILE. With COUNT, it first starts
// itself COUNT times with execve(), and each start must keep both ids.
static int WriteIds(const char *file, int count) {
  char ids[64], left[16];
  const char *first = getenv("FIXES_IDS");
  snprintf(ids, sizeof(ids), "%d %d", getpid(), getppid());
  if (first && strcmp(first, ids)) {
    printf("  execve() changed \"%s\" to \"%s\"\n", first, ids);
    return 1;
  }
  if (count) {
    setenv("FIXES_IDS", ids, 1);
    snprintf(left, sizeof(left), "%d", count - 1);
    execl(GetProgramExecutableName(), "fixes.com", "ids", file, left, (char *)0);
    return 2;
  }
  int fd = open(file, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd == -1 || write(fd, ids, strlen(ids)) == -1 || close(fd)) return 3;
  return 42;
}

static void CheckIds(void) {
  static const char kChild[] = "C111 a child has the id that posix_spawn() gives";
  static const char kShell[] = "C111 each program of cmd.exe has its own id";
  static const char kExec[] = "C111 execve() keeps the ids and the status after cmd.exe";
  char self[PATH_MAX], a[64], b[64], command[2 * PATH_MAX + 200];
  char *child[] = {"fixes.com", "ids", "fixes.a", 0};
  char *cmd[] = {"cmd.exe", "/c", command, 0};
  int ws = -1, id_a = 0, id_b = 0, parent = 0;
  pid_t pid = 0;
  if (!IsWindows()) {
    Skip(kChild, "only on Windows");
    Skip(kShell, "only on Windows");
    Skip(kExec, "only on Windows");
    return;
  }
  strlcpy(self, GetProgramExecutableName(), sizeof(self));
  if (self[0] == '/' && self[1] && self[2] == '/') self[0] = self[1], self[1] = ':';
  for (char *p = self; *p; ++p) {
    if (*p == '/') *p = '\\';
  }

  if (!posix_spawn(&pid, GetProgramExecutableName(), 0, 0, child, environ)) waitpid(pid, &ws, 0);
  ReadText("fixes.a", a);
  sscanf(a, "%d %d", &id_a, &parent);
  printf("  the child %d of %d has \"%s\"\n", pid, getpid(), a);
  Check(kChild, id_a && id_a == pid && parent == getpid());

  id_a = id_b = pid = 0;
  snprintf(command, sizeof(command),
           C107_LOADER "%s ids fixes.a & " C107_LOADER "%s ids fixes.b", self, self);
  if (!posix_spawnp(&pid, cmd[0], 0, 0, cmd, environ)) waitpid(pid, &ws, 0);
  ReadText("fixes.a", a);
  ReadText("fixes.b", b);
  sscanf(a, "%d", &id_a);
  sscanf(b, "%d", &id_b);
  printf("  cmd.exe %d has the programs \"%s\" and \"%s\"\n", pid, a, b);
  Check(kShell, id_a && id_b && id_a != id_b && id_a != pid && id_b != pid);

  // The process that calls execve() stays, because cmd.exe cannot take
  // its new process. The second execve() replaces the first new process.
  ws = -1;
  snprintf(command, sizeof(command), C107_LOADER "%s ids fixes.a 3", self);
  if (!posix_spawnp(&pid, cmd[0], 0, 0, cmd, environ)) waitpid(pid, &ws, 0);
  ReadText("fixes.a", a);
  printf("  after 3 calls of execve(): \"%s\", status %#x\n", a, ws);
  Check(kExec, a[0] && WIFEXITED(ws) && WEXITSTATUS(ws) == 42);
}

// Removes the variables of the libc, so that the checks after C107 and C111
// do not depend on the faults of these two.
#define NO_VARIABLES                                                    \
  "set _COSMO_FDS_V2=& set _COSMO_PID=& set _COSMO_PPID=& "             \
  "set _COSMO_STOP_CHURN=& set _COSMO_STOP_EVENT=& "

// C112: the position in a file that two programs read. fstat() reads the
// first two bytes of the file to find a program. With 5.1.0, that moved the
// position when another program opened the file, such as cmd.exe.
static int StatInput(void) {
  struct stat st;
  alarm(10);
  return fstat(0, &st) || st.st_size != 6;
}

static void CheckPosition(void) {
  static const char what[] = "C112 fstat() keeps the position in the file of cmd.exe";
  char self[PATH_MAX], text[64], command[PATH_MAX + 200];
  char *cmd[] = {"cmd.exe", "/v:on", "/c", command, 0};
  int fd, ok;
  if (!IsWindows()) {
    Skip(what, "only on Windows");
    return;
  }
  strlcpy(self, GetProgramExecutableName(), sizeof(self));
  if (self[0] == '/' && self[1] && self[2] == '/') self[0] = self[1], self[1] = ':';
  for (char *p = self; *p; ++p) {
    if (*p == '/') *p = '\\';
  }
  fd = open("fixes.in", O_WRONLY | O_CREAT | O_TRUNC, 0644);
  ok = fd != -1 && write(fd, "abcd\r\n", 6) == 6;
  close(fd);
  snprintf(command, sizeof(command),
           NO_VARIABLES "(" C107_LOADER "%s stat|| echo fstat failed& set /p x=& echo !x!)<fixes.in>fixes.out", self);
  RunShell(cmd, -1);
  unlink("fixes.in");
  ReadText("fixes.out", text);
  if (strncmp(text, "abcd", 4)) printf("  cmd.exe reads \"%s\"\n", text);
  Check(what, ok && !strncmp(text, "abcd", 4));
}

// C114: kill() of a foreign program. The libc writes a signal into a file
// that only a program of Cosmopolitan reads. With 5.1.0, SIGTERM had no
// effect on another program, and kill(pid, 0) ended a process when pid was
// its number of Windows.
static void CheckForeignKill(void) {
  static const char kTerm[] = "C114 SIGTERM ends a foreign program";
  static const char kZero[] = "C114 kill(pid, 0) does not end a foreign program";
  char *args[] = {"ping.exe", "-n", "10", "127.0.0.1", 0};
  posix_spawn_file_actions_t fa;
  int zero = -1, alive = -1, ws = -1;
  pid_t pid;
  long ms;
  if (!IsWindows()) {
    Skip(kZero, "only on Windows");
    Skip(kTerm, "only on Windows");
    return;
  }
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
  if (posix_spawnp(&pid, args[0], &fa, 0, args, environ)) return Check(kTerm, 0);
  posix_spawn_file_actions_destroy(&fa);
  usleep(500000);
  zero = kill(GetProcessId(__proc_handle(pid)), 0);
  usleep(200000);
  alive = waitpid(pid, &ws, WNOHANG);
  Check(kZero, !zero && !alive);
  ms = Millis();
  if (!alive && !kill(pid, SIGTERM)) waitpid(pid, &ws, 0);
  ms = Millis() - ms;
  printf("  ping ends after %ld ms, status %#x\n", ms, ws);
  Check(kTerm, !alive && WIFSIGNALED(ws) && WTERMSIG(ws) == SIGTERM && ms < 4000);
}

// C115: the position in a file that cmd.exe opens. With 5.1.0, each program
// started at 0, so "program >> file" wrote over the start of the file.
static int ReadInput(void) {
  char line[6];
  alarm(10);
  return read(0, line, 6) != 6 || write(1, line, 6) != 6;
}

static void CheckAppend(void) {
  static const char kAppend[] = "C115 a program writes after >> FILE of cmd.exe";
  static const char kInput[] = "C115 two programs read one file of cmd.exe";
  char self[PATH_MAX], text[64], command[2 * PATH_MAX + 200];
  char *cmd[] = {"cmd.exe", "/c", command, 0};
  int fd;
  if (!IsWindows()) {
    Skip(kAppend, "only on Windows");
    Skip(kInput, "only on Windows");
    return;
  }
  strlcpy(self, GetProgramExecutableName(), sizeof(self));
  if (self[0] == '/' && self[1] && self[2] == '/') self[0] = self[1], self[1] = ':';
  for (char *p = self; *p; ++p) {
    if (*p == '/') *p = '\\';
  }
  snprintf(command, sizeof(command),
           NO_VARIABLES "echo first>fixes.out& " C107_LOADER "%s stdio fixes.result>>fixes.out& "
           "echo third>>fixes.out", self);
  RunShell(cmd, -1);
  unlink("fixes.result");
  ReadText("fixes.out", text);
  if (strcmp(text, "first\r\nsecond\nthird\r\n")) printf("  the file has \"%s\"\n", text);
  Check(kAppend, !strcmp(text, "first\r\nsecond\nthird\r\n"));

  if ((fd = open("fixes.in", O_WRONLY | O_CREAT | O_TRUNC, 0644)) != -1) {
    if (write(fd, "line1\nline2\n", 12) != 12) perror("write");
    close(fd);
  }
  snprintf(command, sizeof(command),
           NO_VARIABLES "(" C107_LOADER "%s input& " C107_LOADER "%s input)<fixes.in>fixes.out", self, self);
  RunShell(cmd, -1);
  unlink("fixes.in");
  ReadText("fixes.out", text);
  if (strcmp(text, "line1\nline2\n")) printf("  the programs read \"%s\"\n", text);
  Check(kInput, !strcmp(text, "line1\nline2\n"));
}

// C116: a file that we open and that a foreign program uses as its stdio.
// With 5.1.0, cmd.exe had no output then ("The parameter is incorrect"), and
// another program started at the position 0, so it wrote over the file.
static void CheckForeignFile(void) {
  static const char kEcho[] = "C116 cmd.exe writes to a file of its parent";
  static const char kProgram[] = "C116 a program of cmd.exe writes to a file of its parent";
  static const char kInput[] = "C116 cmd.exe reads a file of its parent";
  char self[PATH_MAX], text[64], command[PATH_MAX + 200];
  char *cmd[] = {"cmd.exe", "/v:on", "/c", command, 0};
  int fd, n, in;
  if (!IsWindows()) {
    Skip(kEcho, "only on Windows");
    Skip(kProgram, "only on Windows");
    Skip(kInput, "only on Windows");
    return;
  }
  strlcpy(self, GetProgramExecutableName(), sizeof(self));
  if (self[0] == '/' && self[1] && self[2] == '/') self[0] = self[1], self[1] = ':';
  for (char *p = self; *p; ++p) {
    if (*p == '/') *p = '\\';
  }
  for (int i = 0; i < 2; ++i) {
    const char *want = i ? "first\nsecond\nlast\n" : "first\nsecond\r\nlast\n";
    if (i) {
      snprintf(command, sizeof(command), NO_VARIABLES C107_LOADER "%s stdio fixes.result", self);
    } else {
      strlcpy(command, "echo second", sizeof(command));
    }
    if ((fd = open("fixes.out", O_RDWR | O_CREAT | O_TRUNC, 0644)) == -1) perror("fixes.out");
    if (write(fd, "first\n", 6) != 6) perror("write");
    RunShell(cmd, fd);
    if (write(fd, "last\n", 5) != 5) perror("write");
    close(fd);
    unlink("fixes.result");
    ReadText("fixes.out", text);
    if (strcmp(text, want)) printf("  the file has \"%s\"\n", text);
    Check(i ? kProgram : kEcho, !strcmp(text, want));
  }

  // cmd.exe reads more than one line, and then moves the position back.
  if ((fd = open("fixes.in", O_RDWR | O_CREAT | O_TRUNC, 0644)) == -1) perror("fixes.in");
  if (write(fd, "one\r\ntwo\r\nthree", 15) != 15) perror("write");
  lseek(fd, 0, SEEK_SET);
  if (read(fd, text, 5) != 5) perror("read");
  in = dup(0);
  dup2(fd, 0);
  strlcpy(command, "set /p x=& echo !x!", sizeof(command));
  n = open("fixes.out", O_WRONLY | O_CREAT | O_TRUNC, 0644);
  RunShell(cmd, n);
  close(n);
  dup2(in, 0);
  close(in);
  char rest[16] = {0};
  n = read(fd, rest, 15);
  close(fd);
  unlink("fixes.in");
  ReadText("fixes.out", text);
  if (strcmp(text, "two\r\n") || strcmp(rest, "three"))
    printf("  cmd.exe reads \"%s\", and then we read \"%s\"\n", text, rest);
  Check(kInput, !strcmp(text, "two\r\n") && !strcmp(rest, "three"));
}

// C108: the standard handles of a program that execve() starts. The libc
// makes a copy of each handle in the parent process. The number of a copy
// there can be the number of another handle here. With 5.1.0, the copy of
// that other handle then replaced the standard handle.
static int ExecWithManyFiles(void) {
  char *args[] = {"cmd.exe", "/c", "echo hello", 0};
  // Consecutive handles, so one of them has the number of a copy.
  for (int i = 0; i < 300; ++i) {
    if (open("/dev/null", O_RDWR) == -1) return 1;
  }
  execvp(args[0], args);
  return 2;
}

// The numbers of the copies change from process to process, so one start can
// succeed with a libc that has the fault.
static void CheckManyFiles(void) {
  static const char what[] = "C108 execve() with many files keeps the output";
  char *args[] = {"fixes.com", "many", 0};
  int err, ws, n, tries = 0, ok = 1, fds[2];
  posix_spawn_file_actions_t fa;
  char text[64];
  pid_t pid;
  ssize_t rc;
  if (!IsWindows()) {
    Skip(what, "only on Windows");
    return;
  }
  while (ok && tries < 20) {
    ++tries;
    ws = -1;
    n = 0;
    bzero(text, sizeof(text));
    if (pipe2(fds, O_CLOEXEC)) return Check(what, 0);
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    err = posix_spawn(&pid, GetProgramExecutableName(), &fa, 0, args, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(fds[1]);
    if (!err) {
      while (n < sizeof(text) - 1 && (rc = read(fds[0], text + n, sizeof(text) - 1 - n)) > 0) n += rc;
      waitpid(pid, &ws, 0);
    }
    close(fds[0]);
    ok = !strncmp(text, "hello", 5);
    if (!ok) printf("  start %d: error %d, status %#x, the output is \"%s\"\n", tries, err, ws, text);
  }
  if (ok) printf("  %d starts, each with its output\n", tries);
  Check(what, ok);
}

// C25: the close() of one thread, and an open() and a close() of another
// thread that gets the same number from the kernel. With 5.1.0, the
// second close() gave EBADF.
static atomic_int close_errors;

static void *OpenClose(void *arg) {
  for (int i = 0; i < 100000 && !close_errors; ++i) {
    int fd = open("/dev/null", O_RDONLY);
    if (fd == -1 || close(fd)) ++close_errors;
  }
  return 0;
}

// C109: the compilers put a call of __get_tls_REG() or __add_tls_REG() in
// place of a read of %fs:0. A compiler can do that read between a compare
// and its jump, so the call must keep the flags of the CPU.
static void CheckTlsFlags(void) {
  static const char what[] = "C109 a read of thread-local data keeps the flags";
#ifdef __x86_64__
  int ok = 1;
  for (int value = 1; value <= 2; ++value) {
    unsigned char below[2], equal[2];
    long pointer;
    asm volatile("cmpl\t$2,%3\n\tcall\t__get_tls_rdx\n\tsetb\t%0\n\tsete\t%1"
                 : "=m"(below[0]), "=m"(equal[0]), "=&d"(pointer)
                 : "r"(value)
                 : "cc", "memory");
    asm volatile("cmpl\t$2,%3\n\tcall\t__add_tls_rdx\n\tsetb\t%0\n\tsete\t%1"
                 : "=m"(below[1]), "=m"(equal[1]), "+&d"(pointer)
                 : "r"(value)
                 : "cc", "memory");
    for (int i = 0; i < 2; ++i) ok &= below[i] == (value < 2) && equal[i] == (value == 2);
  }
  Check(what, ok);
#else
  Skip(what, "only x86_64 has these calls");
#endif
}

// C110: an empty datagram. The receiver must get it, with the address of
// the sender, before the next datagram.
static void CheckEmptyDatagram(void) {
  struct sockaddr_in to = Loopback(), me = Loopback(), from = {0};
  socklen_t n = sizeof(to), m = sizeof(me), k = sizeof(from);
  int in = socket(AF_INET, SOCK_DGRAM, 0), out = socket(AF_INET, SOCK_DGRAM, 0);
  int ok = !bind(in, (void *)&to, sizeof(to)) && !getsockname(in, (void *)&to, &n) &&
           !bind(out, (void *)&me, sizeof(me)) && !getsockname(out, (void *)&me, &m);
  char buf[16];
  ssize_t sent[4], got[4] = {-2, -2, -2, -2};
  sent[0] = sendto(out, "", 0, 0, (void *)&to, sizeof(to));
  if (sent[0]) printf("  sendto() of an empty datagram: %s\n", strerror(errno));
  sent[1] = sendto(out, "x", 1, 0, (void *)&to, sizeof(to));
  ok = ok && !connect(out, (void *)&to, sizeof(to));
  sent[2] = send(out, "", 0, 0);
  sent[3] = send(out, "xy", 2, 0);
  for (int i = 0; i < 4; ++i) {
    struct pollfd p = {in, POLLIN};
    if (poll(&p, 1, 5000) != 1) break;
    k = sizeof(from);
    got[i] = recvfrom(in, buf, sizeof(buf), 0, (void *)&from, &k);
    ok = ok && from.sin_port == me.sin_port;
  }
  close(in);
  close(out);
  printf("  datagrams: sent %zd %zd %zd %zd, received %zd %zd %zd %zd\n", sent[0], sent[1],
         sent[2], sent[3], got[0], got[1], got[2], got[3]);
  Check("C110 an empty datagram arrives", ok && !sent[0] && sent[1] == 1 && !sent[2] &&
        sent[3] == 2 && !got[0] && got[1] == 1 && !got[2] && got[3] == 2);
}

static void CheckCloseRace(void) {
  pthread_t t[8];
  int z[40], ok = 1;
  if (IsWindows()) {
    Skip("C25 close() of a file while other threads open files", "only on Unix");
    return;
  }
  // The files of /zip give the table of the libc an entry for each number.
  for (int i = 0; i < 40; ++i) z[i] = open("/zip/.cosmo", O_RDONLY);
  for (int i = 0; i < 40; ++i) ok = !close(z[i]) && ok;
  for (int i = 0; i < 8; ++i) ok = !pthread_create(t + i, 0, OpenClose, 0) && ok;
  for (int i = 0; i < 8; ++i) pthread_join(t[i], 0);
  Check("C25 close() of a file while other threads open files", ok && !close_errors);
}

// The result of a child: its exit status, or -1. An alarm ends a child
// that does not end, so that the checks after it run. A child that needs
// more time sets its own alarm.
static int Child(int (*f)(void)) {
  int ws;
  pid_t pid = fork();
  if (!pid) {
    alarm(120);
    _Exit(f());
  }
  if (pid == -1 || waitpid(pid, &ws, 0) != pid || !WIFEXITED(ws)) return -1;
  return WEXITSTATUS(ws);
}

// C47, in a child: 0 when pledge("inet") allows the buffer options and
// still refuses TCP_CONGESTION, 1 when it does not, 2 with no pledge().
static int PledgeChild(void) {
  int fd = socket(AF_INET, SOCK_STREAM, 0), v = 0, ok = fd != -1;
  socklen_t n = sizeof(v);
  struct linger lg = {0, 0};
  socklen_t ln = sizeof(lg);
  char cc[32];
  socklen_t ccn = sizeof(cc);
  __pledge_mode = PLEDGE_PENALTY_RETURN_EPERM;
  if (pledge("stdio inet", 0)) return 2;
  ok = ok && !getsockopt(fd, SOL_SOCKET, SO_SNDBUF, &v, &n);
  ok = ok && !setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &v, sizeof(v));
  ok = ok && !getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &v, &n);
  ok = ok && !setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &v, sizeof(v));
  ok = ok && !getsockopt(fd, SOL_SOCKET, SO_LINGER, &lg, &ln);
  ok = ok && !setsockopt(fd, SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
  ok = ok && !getsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &v, &n);
  ok = ok && getsockopt(fd, IPPROTO_TCP, TCP_CONGESTION, cc, &ccn) == -1 && errno == EPERM;
  return !ok;
}

static void CheckPledge(void) {
  if (!IsLinux()) {
    Skip("C47 pledge(\"inet\") allows the buffer options of a socket", "Linux only");
    return;
  }
  int rc = Child(PledgeChild);
  if (rc == 2) {
    Skip("C47 pledge(\"inet\") allows the buffer options of a socket", "no pledge()");
    return;
  }
  Check("C47 pledge(\"inet\") allows the buffer options of a socket, and not TCP_CONGESTION",
        rc == 0);
}

// C113, in a child: 0 when pledge("inet") allows an option only at its own
// level, 1 when it does not, 2 with no pledge(). With 5.1.0, the number of
// IPV6_V6ONLY also allowed SO_ATTACH_FILTER (26) of SOL_SOCKET.
static int PledgeLevelChild(void) {
  int fd = socket(AF_INET, SOCK_STREAM, 0), v, ok = fd != -1;
  socklen_t n = sizeof(v);
  __pledge_mode = PLEDGE_PENALTY_RETURN_EPERM;
  if (pledge("stdio inet", 0)) return 2;
  static int options[][2] = {
      {IPPROTO_IP, IP_TOS}, {IPPROTO_IP, IP_TTL}, {IPPROTO_TCP, TCP_KEEPINTVL}, {IPPROTO_TCP, TCP_KEEPCNT}};
  for (int i = 0; i < 4; ++i) {
    v = 16;
    ok = ok && !setsockopt(fd, options[i][0], options[i][1], &v, sizeof(v));
    v = 0;
    ok = ok && !getsockopt(fd, options[i][0], options[i][1], &v, &n) && v == 16;
  }
  v = 0;
  ok = ok && setsockopt(fd, SOL_SOCKET, 26, &v, sizeof(v)) == -1 && errno == EPERM;
  return !ok;
}

// C113, in a child: 0 when "cpath" makes a file, and does not read one.
static int PledgePathChild(void) {
  __pledge_mode = PLEDGE_PENALTY_RETURN_EPERM;
  if (pledge("stdio cpath", 0)) return 2;
  int fd = open("fixes.new", O_WRONLY | O_CREAT | O_EXCL, 0600);
  int ok = fd != -1;
  return !(ok && open("fixes.new", O_RDONLY) == -1 && errno == EPERM);
}

static void CheckPledgeLevels(void) {
  static const char kLevel[] = "C113 pledge(\"inet\") allows an option only at its level";
  static const char kPath[] = "C113 pledge(\"cpath\") does not read a file";
  if (!IsLinux()) {
    Skip(kLevel, "Linux only");
    Skip(kPath, "Linux only");
    return;
  }
  int rc = Child(PledgeLevelChild);
  rc == 2 ? Skip(kLevel, "no pledge()") : Check(kLevel, rc == 0);
  unlink("fixes.new");
  rc = Child(PledgePathChild);
  rc == 2 ? Skip(kPath, "no pledge()") : Check(kPath, rc == 0);
  unlink("fixes.new");
}

// C50, in a child: 0 when unveil() controls the removal of files, 1 when
// it does not, 2 with no unveil().
static char g_inside[512], g_outside[512];
static int UnveilChild(void) {
  char a[600], b[600];
  snprintf(a, sizeof(a), "%s/file", g_inside);
  snprintf(b, sizeof(b), "%s/file", g_outside);
  if (unveil(g_inside, "rwc") || unveil(0, 0)) return 2;
  int out = unlink(b), out_err = errno;
  int in = unlink(a);
  return !(out == -1 && out_err == EACCES && in == 0);
}

static void Touch(const char *dir) {
  char f[600];
  snprintf(f, sizeof(f), "%s/file", dir);
  mkdir(dir, 0755);
  close(open(f, O_WRONLY | O_CREAT | O_TRUNC, 0644));
}

static void Remove(const char *dir) {
  char f[600];
  snprintf(f, sizeof(f), "%s/file", dir);
  unlink(f);
  rmdir(dir);
}

static void CheckUnveil(void) {
  if (!IsLinux()) {
    Skip("C50 unveil() controls the removal of files", "Linux only");
    return;
  }
  char cwd[400];
  if (!getcwd(cwd, sizeof(cwd))) cwd[0] = 0;
  snprintf(g_inside, sizeof(g_inside), "%s/fixes-in.%d", cwd, getpid());
  snprintf(g_outside, sizeof(g_outside), "%s/fixes-out.%d", cwd, getpid());
  Touch(g_inside);
  Touch(g_outside);
  int rc = cwd[0] ? Child(UnveilChild) : 2;
  Remove(g_inside);
  Remove(g_outside);
  if (rc == 2) {
    Skip("C50 unveil() controls the removal of files", "no Landlock");
    return;
  }
  Check("C50 unveil() refuses unlink() outside its paths, and allows it with \"c\"", rc == 0);
}

// C69, in a child: 0 when a wait with a deadline that passed ends at
// once with ETIMEDOUT. On macOS, the wait did not end: the relative
// timeout was 0, and ulock_wait() waits forever for a timeout of 0. The
// alarm ends a child that waits.
static struct timespec Past(clockid_t clock) {
  struct timespec ts;
  clock_gettime(clock, &ts);
  ts.tv_sec -= 1;
  return ts;
}

static int DeadlineChild(void) {
  static atomic_int w;
  static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
  static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
  alarm(5);
  struct timespec at = Past(CLOCK_MONOTONIC);
  if (cosmo_futex_wait(&w, 0, PTHREAD_PROCESS_PRIVATE, CLOCK_MONOTONIC, &at) != -ETIMEDOUT)
    return 1;
  at = Past(CLOCK_REALTIME);
  pthread_mutex_lock(&mu);
  int rc = pthread_cond_timedwait(&cv, &mu, &at);
  pthread_mutex_unlock(&mu);
  return rc == ETIMEDOUT ? 0 : 2;
}

static void CheckDeadline(void) {
  long t0 = Millis();
  int rc = Child(DeadlineChild);
  long ms = Millis() - t0;
  printf("  a futex wait and pthread_cond_timedwait() 1 s after the deadline: %d in %ld ms\n", rc, ms);
  Check("C69 a wait with a deadline that passed gives ETIMEDOUT at once", rc == 0 && ms < 2000);
}

// C71, in a child: 0 when two threads that wait on a condition variable,
// one with a deadline and one with no deadline, live through 20 signal
// handlers each. On NetBSD, these waits of nsync use the semaphores of
// the kernel: a handler gave EINTR, and an assert of nsync stopped the
// process. The alarm ends a child that waits.
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static atomic_int g_handled, g_done;

static void OnUsr1(int sig) {
  (void)sig;
  ++g_handled;
}

static void *TimedWaiter(void *arg) {
  struct timespec at;
  (void)arg;
  clock_gettime(CLOCK_REALTIME, &at);
  at.tv_sec += 2;
  pthread_mutex_lock(&g_mu);
  int rc = 0;
  while (!g_done && rc != ETIMEDOUT)
    rc = pthread_cond_timedwait(&g_cv, &g_mu, &at);
  pthread_mutex_unlock(&g_mu);
  return (void *)(intptr_t)(rc == 0 || rc == ETIMEDOUT);
}

static void *Waiter(void *arg) {
  (void)arg;
  pthread_mutex_lock(&g_mu);
  while (!g_done)
    pthread_cond_wait(&g_cv, &g_mu);
  pthread_mutex_unlock(&g_mu);
  return (void *)1;
}

static int SignalChild(void) {
  struct sigaction sa = {.sa_handler = OnUsr1};
  pthread_t t[2];
  void *ok[2];
  alarm(10);
  sigemptyset(&sa.sa_mask);
  sigaction(SIGUSR1, &sa, 0);
  pthread_create(&t[0], 0, TimedWaiter, 0);
  pthread_create(&t[1], 0, Waiter, 0);
  usleep(100000);
  for (int i = 0; i < 20; i++) {
    pthread_kill(t[0], SIGUSR1);
    pthread_kill(t[1], SIGUSR1);
    usleep(10000);
  }
  pthread_mutex_lock(&g_mu);
  g_done = 1;
  pthread_cond_broadcast(&g_cv);
  pthread_mutex_unlock(&g_mu);
  pthread_join(t[0], &ok[0]);
  pthread_join(t[1], &ok[1]);
  return ok[0] && ok[1] && g_handled > 0 ? 0 : 1;
}

static void CheckSignalWait(void) {
  long t0 = Millis();
  int rc = Child(SignalChild);
  long ms = Millis() - t0;
  printf("  two waits on a condition variable, 20 signal handlers each: %d in %ld ms\n", rc, ms);
  Check("C71 a signal handler does not stop a wait on a condition variable", rc == 0);
}

// C72, in a child: 0 when siglongjmp() to a sigsetjmp() that saved the
// signal mask keeps the registers of the caller, 1 when a register is
// wrong, 2 when the mask did not come back. On aarch64, sigsetjmp() kept
// x19 of the caller in the slot of the mask, and siglongjmp() gave the
// caller the mask in x19.
static sigjmp_buf c72_jb;

static __attribute__((__noinline__)) void Jump72(void) {
  siglongjmp(c72_jb, 1);
}

static long Mix72(long a, long b, long c, long d, long e, long f) {
  return a ^ b * 3 ^ c * 5 ^ d * 7 ^ e * 11 ^ f * 13;
}

// The six values stay in registers that a call keeps.
static __attribute__((__noinline__)) long Keep72(long v) {
  long a = v + 1, b = v * 3, c = v + 5, d = v * 7, e = v + 11, f = v * 13;
  if (!sigsetjmp(c72_jb, 1)) {
    sigset_t s;
    sigemptyset(&s);
    sigaddset(&s, SIGUSR2);
    sigprocmask(SIG_UNBLOCK, &s, 0);
    Jump72();
  }
  return Mix72(a, b, c, d, e, f);
}

static int JumpChild(void) {
  sigset_t s, now;
  long v = (long)getpid() + 1000;
  sigemptyset(&s);
  sigaddset(&s, SIGUSR2);
  sigprocmask(SIG_BLOCK, &s, 0);
  if (Keep72(v) != Mix72(v + 1, v * 3, v + 5, v * 7, v + 11, v * 13)) return 1;
  sigprocmask(SIG_BLOCK, 0, &now);
  return sigismember(&now, SIGUSR2) ? 0 : 2;
}

static void CheckJump(void) {
  int rc = Child(JumpChild);
  printf("  siglongjmp() to a sigsetjmp() that saved the mask: %d\n", rc);
  Check("C72 siglongjmp() keeps the registers of the caller and the mask", rc == 0);
}

// C73, in a child: 0 when a signal handler gets the thread pointer while
// the interrupted code holds another value in x28, 1 when the handler of
// an asynchronous signal did not run, 2 when the handler of a fault did
// not run. Assembly code of other projects (OpenSSL) uses x28 as a
// register that a call keeps, so it can hold any value at a signal. A
// handler that uses errno then faults, or writes to a wrong place.
static atomic_int c73_async, c73_stop;
static sigjmp_buf c73_jb;

// Puts a bad value in x28 for a short time. With fault, it reads the
// address 0 while x28 has that value.
static __attribute__((__noinline__)) void Garble73(long n, int fault) {
#ifdef __aarch64__
  if (fault) {
    asm volatile("mov\tx9,x28\n\t"
                 "mov\tx28,#16\n\t"
                 "mov\tx10,#0\n\t"
                 "ldr\tx10,[x10]\n\t"
                 "mov\tx28,x9"
                 : : : "x9", "x10", "memory");
  } else {
    asm volatile("mov\tx9,x28\n\t"
                 "mov\tx28,#16\n"
                 "1:\tsubs\t%0,%0,#1\n\t"
                 "b.ne\t1b\n\t"
                 "mov\tx28,x9"
                 : "+r"(n) : : "x9", "cc", "memory");
  }
#else
  if (fault) *(volatile long *)0;
  while (n--) asm volatile("" ::: "memory");
#endif
}

static void OnUsr73(int sig) {
  int e = errno;  // errno is in the thread block
  atomic_fetch_add(&c73_async, 1);
  errno = e;
}

static void OnSegv73(int sig) {
  int e = errno;
  errno = e;
  siglongjmp(c73_jb, 1);
}

static void *Garbler73(void *arg) {
  while (!atomic_load(&c73_stop)) Garble73(100000, 0);
  return 0;
}

static int GarbleChild(void) {
  pthread_t th;
  struct sigaction sa = {.sa_handler = OnUsr73};
  sigaction(SIGUSR1, &sa, 0);
  sa.sa_handler = OnSegv73;
  sigaction(SIGSEGV, &sa, 0);
  if (pthread_create(&th, 0, Garbler73, 0)) return 3;
  long t0 = Millis();
  while (atomic_load(&c73_async) < 200 && Millis() - t0 < 5000) {
    pthread_kill(th, SIGUSR1);
    usleep(1000);
  }
  atomic_store(&c73_stop, 1);
  pthread_join(th, 0);
  if (atomic_load(&c73_async) < 200) return 1;
  if (!sigsetjmp(c73_jb, 1)) {
    Garble73(0, 1);
    return 2;
  }
  return 0;
}

#ifdef __aarch64__
// Gives tpidr_el0. cosmocc replaces "mrs xN,tpidr_el0" in the assembly text
// and in the object, except in this section.
long ReadTpidr(void);
asm(".section .privileged.tpidr,\"ax\",%progbits\n"
    ".globl\tReadTpidr\n"
    ".type\tReadTpidr,%function\n"
    "ReadTpidr:\n"
    "\tnop\n"
    "\t.inst\t0xd53bd040\n"  // mrs x0,tpidr_el0
    "\tret\n"
    ".size\tReadTpidr,.-ReadTpidr\n"
    ".previous");
#endif

static void CheckGarble(void) {
  int rc = Child(GarbleChild);
  printf("  a signal while x28 holds another value: %d\n", rc);
  Check("C73 a signal handler gets the thread pointer when x28 holds another value", rc == 0);
#ifdef __aarch64__
  // XNU keeps the number of the cpu in tpidr_el0, and malloc() of
  // libSystem reads it. The libc must not write it there.
  if (IsXnu()) {
    long tp = ReadTpidr();
    printf("  tpidr_el0 at main on XNU: %#lx\n", tp);
    Check("C73 the libc does not write tpidr_el0 on XNU", (unsigned long)tp < 4096);
  }
#endif
}

// C75: on XNU, a wait with no deadline ended with ETIMEDOUT after 71.6
// minutes, and a wait with a later deadline ended at 71.6 minutes too.
// ulock_wait() got the timeout -1u (2^32 - 1 microseconds), and only the
// timeout 0 is no timeout for it. A program that accepts only 0 from
// pthread_cond_wait(), such as the Erlang VM, then calls abort().
//
// The quick check, in a child: 0 when a futex wait and a wait on a
// condition variable, each with a deadline of 2 hours, end at their wake.
// The long check ("fixes.com long") waits longer than the 71.6 minutes.
static atomic_int g_far_word;

static struct timespec After(clockid_t clock, long seconds) {
  struct timespec ts;
  clock_gettime(clock, &ts);
  ts.tv_sec += seconds;
  return ts;
}

static void *FarWaker(void *arg) {
  (void)arg;
  usleep(200000);
  atomic_store(&g_far_word, 1);
  cosmo_futex_wake(&g_far_word, 1, PTHREAD_PROCESS_PRIVATE);
  usleep(200000);
  pthread_mutex_lock(&g_mu);
  g_done = 1;
  pthread_cond_broadcast(&g_cv);
  pthread_mutex_unlock(&g_mu);
  return 0;
}

static int FarDeadlineChild(void) {
  pthread_t th;
  int rc = 0;
  alarm(10);
  struct timespec at = After(CLOCK_MONOTONIC, 7200);
  if (pthread_create(&th, 0, FarWaker, 0)) return 3;
  while (!atomic_load(&g_far_word) && !rc)
    rc = cosmo_futex_wait(&g_far_word, 0, PTHREAD_PROCESS_PRIVATE, CLOCK_MONOTONIC, &at);
  if (rc && rc != -EAGAIN) return 1;
  at = After(CLOCK_REALTIME, 7200);
  rc = 0;
  pthread_mutex_lock(&g_mu);
  while (!g_done && !rc)
    rc = pthread_cond_timedwait(&g_cv, &g_mu, &at);
  pthread_mutex_unlock(&g_mu);
  pthread_join(th, 0);
  return rc ? 2 : 0;
}

static void CheckFarDeadline(void) {
  long t0 = Millis();
  int rc = Child(FarDeadlineChild);
  long ms = Millis() - t0;
  printf("  a futex wait and pthread_cond_timedwait() with a deadline of 2 hours: %d in %ld ms\n", rc, ms);
  Check("C75 a wait with a deadline of 2 hours ends at its wake", rc == 0 && ms < 5000);
}

// The long check of C75, in a child: the count of the waits that fail.
// Each wait starts at the time 0. `part` is the time of the fault (4,295
// seconds), and `margin` is the time between two events after it.
//
// 1. pthread_cond_wait(), sem_wait() and pthread_join() have no deadline.
//    Each of them ends with 0 at its wake, at part + 2 margins.
// 2. pthread_cond_timedwait() with a deadline at part + margin, and no
//    wake, gives ETIMEDOUT at its deadline.
// 3. pthread_cond_timedwait() with a deadline at 2 parts + 3 margins
//    ends with 0 at the wake.
static long g_long_t0, g_long_part, g_long_margin;
static pthread_mutex_t g_long_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_long_cv = PTHREAD_COND_INITIALIZER;
static pthread_mutex_t g_long_mu2 = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_long_cv2 = PTHREAD_COND_INITIALIZER;
static sem_t g_long_sem;
static atomic_int g_long_done;

struct LongResult {
  int rc, bad;
  long ms;
};

static long LongMillis(void) {
  return Millis() - g_long_t0;
}

// Sleeps until `seconds` after the start, in parts of 10 seconds or less.
static void LongSleepUntil(long seconds) {
  long left;
  while ((left = seconds * 1000 - LongMillis()) > 0)
    usleep(left > 10000 ? 10000000 : left * 1000);
}

// Prints the result of a wait at once, because a fault of another wait
// can stop the child. A wait ends at its event `at`, or a little later
// on a machine with load.
static void LongEnd(const char *what, struct LongResult *r, int want, long at) {
  r->ms = LongMillis();
  r->bad = !(r->rc == want && r->ms >= at * 1000 - 1000 && r->ms < at * 1000 + 30000);
  printf("  %s: %d after %ld ms (%s)\n", what, r->rc, r->ms, r->bad ? "bad" : "good");
}

static long LongDeadline(void) {
  return g_long_part + g_long_margin;
}

static long LongWake(void) {
  return g_long_part + 2 * g_long_margin;
}

static void *LongCond(void *arg) {
  struct LongResult *r = arg;
  pthread_mutex_lock(&g_long_mu);
  while (!g_long_done && !r->rc)
    r->rc = pthread_cond_wait(&g_long_cv, &g_long_mu);
  pthread_mutex_unlock(&g_long_mu);
  LongEnd("pthread_cond_wait()", r, 0, LongWake());
  return 0;
}

static void *LongSem(void *arg) {
  struct LongResult *r = arg;
  r->rc = sem_wait(&g_long_sem) ? errno : 0;
  LongEnd("sem_wait()", r, 0, LongWake());
  return 0;
}

static void *LongTimed(void *arg) {
  struct LongResult *r = arg;
  struct timespec at = After(CLOCK_REALTIME, LongDeadline());
  pthread_mutex_lock(&g_long_mu2);
  while (!r->rc)
    r->rc = pthread_cond_timedwait(&g_long_cv2, &g_long_mu2, &at);
  pthread_mutex_unlock(&g_long_mu2);
  LongEnd("pthread_cond_timedwait() with no wake", r, ETIMEDOUT, LongDeadline());
  return 0;
}

static void *LongTimedWake(void *arg) {
  struct LongResult *r = arg;
  struct timespec at = After(CLOCK_REALTIME, 2 * g_long_part + 3 * g_long_margin);
  pthread_mutex_lock(&g_long_mu);
  while (!g_long_done && !r->rc)
    r->rc = pthread_cond_timedwait(&g_long_cv, &g_long_mu, &at);
  pthread_mutex_unlock(&g_long_mu);
  LongEnd("pthread_cond_timedwait() with a wake", r, 0, LongWake());
  return 0;
}

static void *LongSleeper(void *arg) {
  (void)arg;
  LongSleepUntil(LongWake());
  return 0;
}

static void *LongWaker(void *arg) {
  (void)arg;
  LongSleepUntil(LongWake());
  pthread_mutex_lock(&g_long_mu);
  g_long_done = 1;
  pthread_cond_broadcast(&g_long_cv);
  pthread_mutex_unlock(&g_long_mu);
  sem_post(&g_long_sem);
  return 0;
}

static void *LongProgress(void *arg) {
  (void)arg;
  for (long s = 600; s < LongWake(); s += 600) {
    LongSleepUntil(s);
    printf("  %ld minutes\n", s / 60);
  }
  return 0;
}

static int LongChild(void) {
  enum { COND, SEM, TIMED, WAKE, JOIN, COUNT };
  static struct LongResult r[COUNT];
  pthread_t th[COUNT], waker, progress;
  int bad = 0;
  alarm(LongWake() + 300);
  sem_init(&g_long_sem, 0, 0);
  g_long_t0 = Millis();
  if (pthread_create(&th[COND], 0, LongCond, &r[COND]) ||
      pthread_create(&th[SEM], 0, LongSem, &r[SEM]) ||
      pthread_create(&th[TIMED], 0, LongTimed, &r[TIMED]) ||
      pthread_create(&th[WAKE], 0, LongTimedWake, &r[WAKE]) ||
      pthread_create(&th[JOIN], 0, LongSleeper, 0) ||
      pthread_create(&waker, 0, LongWaker, 0) ||
      pthread_create(&progress, 0, LongProgress, 0))
    return 100;
  r[JOIN].rc = pthread_join(th[JOIN], 0);
  LongEnd("pthread_join()", &r[JOIN], 0, LongWake());
  pthread_join(th[COND], 0);
  pthread_join(th[SEM], 0);
  pthread_join(th[TIMED], 0);
  pthread_join(th[WAKE], 0);
  pthread_join(waker, 0);
  pthread_join(progress, 0);
  for (int i = 0; i < COUNT; i++) bad += r[i].bad;
  return bad;
}

static void CheckLongWait(long part, long margin) {
  g_long_part = part;
  g_long_margin = margin;
  printf("  waits of %ld seconds, with an event each %ld seconds after that\n", part, margin);
  int rc = Child(LongChild);
  printf("  the waits that failed: %d\n", rc);
  Check("C75 a wait of more than 71.6 minutes ends only at its wake or its deadline", rc == 0);
}

// C76: a crash report ends, and threads that crash at the same time end
// the process. On macOS arm64, 30 threads of the Erlang VM called abort()
// at the same time. The process did not end, and it used 1,700% of the
// processors:
//
// - The report runs addr2line for each frame, and then calls wait4(). The
//   Erlang VM ignores SIGCHLD, so the system removes a child at its end.
//   On XNU, a wait4() that waits at that time continues only when the
//   process has no other child, and the VM always has one. The thread
//   with the report waited for good.
// - Only one thread at a time makes a report. Each other thread waited
//   for it in a loop with no pause and no limit.
//
// CrashChild(), in a child: 16 threads call abort() at the same time,
// with the crash reports on. The alarm ends a child that does not end.
//
// 1. CRASH_SLOW: addr2line is a program that does not end. The report
//    waits 5 seconds for it at most.
// 2. CRASH_IGNORE: the program ignores SIGCHLD and has another child,
//    and addr2line ends at once.
// 3. CRASH_FULL: the report goes to a pipe that is full, so the thread
//    that makes the report stops for good. The other threads end the
//    process after 10 seconds.
//
// The report of Windows starts no addr2line, and its log does not go to
// a pipe of the check. Thus Windows runs only the first child.
#define CRASH_THREADS 16
enum { CRASH_SLOW, CRASH_IGNORE, CRASH_FULL };
static pthread_barrier_t g_crash_gate;
static char g_crash_slow[512], g_crash_fast[512];

static void *Crasher(void *arg) {
  (void)arg;
  pthread_barrier_wait(&g_crash_gate);
  abort();
}

static void CrashChild(int mode) {
  pthread_t th;
  int fds[2];
  alarm(60);
  if (mode == CRASH_FULL) {
    // The log of the libc goes to the write end of a pipe that is full.
    // This child keeps the read end open and does not read it.
    char num[16], block[4096] = {0};
    if (pipe(fds)) _Exit(3);
    fcntl(fds[1], F_SETFL, O_NONBLOCK);
    while (write(fds[1], block, sizeof(block)) > 0) {
    }
    while (write(fds[1], block, 1) > 0) {
    }
    fcntl(fds[1], F_SETFL, 0);
    snprintf(num, sizeof(num), "%d", fds[1]);
    setenv("KPRINTF_LOG", num, 1);
  } else {
    // The report of this child goes to no terminal. On Windows, the libc
    // reads KPRINTF_LOG from the environment of the process.
    if (IsWindows()) {
      SetEnvironmentVariable(u"KPRINTF_LOG", u"NUL");
    } else {
      setenv("KPRINTF_LOG", "/dev/null", 1);
    }
    setenv("ADDR2LINE", mode == CRASH_SLOW ? g_crash_slow : g_crash_fast, 1);
  }
  if (mode == CRASH_IGNORE) {
    // The other child lives until this process and each addr2line end:
    // then its read gets the end of the pipe.
    char c;
    if (pipe(fds)) _Exit(3);
    signal(SIGCHLD, SIG_IGN);
    pid_t other = fork();
    if (other == -1) _Exit(3);
    if (!other) {
      close(fds[1]);
      read(fds[0], &c, 1);
      _Exit(0);
    }
    close(fds[0]);
  }
  ShowCrashReports();
  pthread_barrier_init(&g_crash_gate, 0, CRASH_THREADS);
  for (int i = 1; i < CRASH_THREADS; i++)
    if (pthread_create(&th, 0, Crasher, 0)) _Exit(4);
  Crasher(0);
}

struct CrashResult {
  int ws;
  long ms, cpu;
};

static pid_t CrashStart(int mode) {
  pid_t pid = fork();
  if (!pid) {
    CrashChild(mode);
    _Exit(5);
  }
  return pid;
}

// Waits for the `n` children of `pids`, in the order of their ends, so
// each result has the time of its child.
static void CrashEnd(const pid_t *pids, struct CrashResult *r, int n, long t0) {
  int left = 0;
  for (int i = 0; i < n; i++) {
    r[i] = (struct CrashResult){-1, 0, 0};
    left += pids[i] != -1;
  }
  while (left--) {
    int ws;
    struct rusage ru = {0};
    pid_t pid = wait4(-1, &ws, 0, &ru);
    if (pid == -1) break;
    for (int i = 0; i < n; i++) {
      if (pids[i] != pid) continue;
      r[i].ws = ws;
      r[i].ms = Millis() - t0;
      r[i].cpu = (ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000L +
                 (ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1000;
    }
  }
}

// After a report, abort() ends the process with the signal on XNU. On
// the other systems the signal stays blocked, and abort() ends the
// process with the status 128 + SIGABRT.
static int CrashGood(struct CrashResult r) {
  if (r.ws == -1 || r.ms >= 30000 || r.cpu >= 5000) return 0;
  if (WIFSIGNALED(r.ws)) return WTERMSIG(r.ws) == SIGABRT;
  return WIFEXITED(r.ws) && WEXITSTATUS(r.ws) == 128 + SIGABRT;
}

// Makes a program for the variable ADDR2LINE.
static void CrashTool(char *path, size_t size, const char *cwd, const char *name,
                      const char *text) {
  snprintf(path, size, "%s/fixes-%s.%d", cwd, name, getpid());
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
    chmod(path, 0755);
  }
}

static void CheckCrash(void) {
  char cwd[400];
  const char *ignore_what = "C76 a crash report ends in a program that ignores SIGCHLD and has another child";
  const char *full_what = "C76 threads that crash at the same time end the process when the report stops";
  if (!getcwd(cwd, sizeof(cwd))) {
    Check("C76 threads that crash at the same time end the process (no directory)", 0);
    return;
  }
  CrashTool(g_crash_slow, sizeof(g_crash_slow), cwd, "slow", "#!/bin/sh\nexec sleep 120\n");
  CrashTool(g_crash_fast, sizeof(g_crash_fast), cwd, "fast", "#!/bin/sh\nexit 1\n");
  long t0 = Millis();
  pid_t pids[3];
  struct CrashResult r[3];
  pids[CRASH_SLOW] = CrashStart(CRASH_SLOW);
  pids[CRASH_IGNORE] = IsWindows() ? -1 : CrashStart(CRASH_IGNORE);
  pids[CRASH_FULL] = IsWindows() ? -1 : CrashStart(CRASH_FULL);
  CrashEnd(pids, r, 3, t0);
  struct CrashResult a = r[CRASH_SLOW], b = r[CRASH_IGNORE], c = r[CRASH_FULL];
  unlink(g_crash_slow);
  unlink(g_crash_fast);
  printf("  16 threads call abort(), and addr2line does not end: status %#x in %ld ms, %ld ms of CPU\n",
         a.ws, a.ms, a.cpu);
  Check("C76 threads that crash at the same time end the process", CrashGood(a));
  if (IsWindows()) {
    Skip(ignore_what, "not on Windows");
    Skip(full_what, "not on Windows");
    return;
  }
  printf("  16 threads call abort(), SIGCHLD is ignored, and another child lives: status %#x in %ld ms, %ld ms of CPU\n",
         b.ws, b.ms, b.cpu);
  Check(ignore_what, CrashGood(b));
  printf("  16 threads call abort(), and the report stops at a full pipe: status %#x in %ld ms, %ld ms of CPU\n",
         c.ws, c.ms, c.cpu);
  Check(full_what, CrashGood(c));
}

// C45. The libc of the official cosmocc does not have this function:
// with that libc, the weak name is null, and the check fails.
struct AddrSize __get_main_stack_from(uintptr_t, uintptr_t, size_t, uintptr_t,
                                      size_t);
#pragma weak __get_main_stack_from

// C45: Rosetta can put the vdso below the main stack, in the estimate of
// the stack (RLIMIT_STACK, not more than 1 TiB). Then the estimate starts
// at the end of the vdso. Before the fix, the bottom was the sum of the
// old bottom and the address of the vdso, and the size wrapped around.
static void CheckMainStackVdso(void) {
  const char *what = "C45 the estimate of the main stack starts above a vdso below the stack";
  uintptr_t top = 0x7ffffffff000, start = 0x7fffffffe000;
  uintptr_t vdso = top - (64ul << 20);
  size_t size = 1ul << 40;
  if (!__get_main_stack_from) {
    Check(what, 0);
    return;
  }
  struct AddrSize s = __get_main_stack_from(start, top, size, vdso, 8192);
  Check(what, (uintptr_t)s.addr == vdso + 8192 && s.size == top - (vdso + 8192));
}

// 1 when cosmo_stack_alloc() uses slackmap() for a stack of this size:
// on Linux, when the stack is not larger than RLIMIT_STACK.
static int UsesSlackmap(size_t stacksize) {
  struct rlimit rl;
  if (!IsLinux() || getrlimit(RLIMIT_STACK, &rl)) return 0;
  return stacksize <= (rl.rlim_cur & -(size_t)getpagesize());
}

static int Overlaps(char *a, size_t n, char *b, size_t m) {
  return a < b + m && b < a + n;
}

// C45, in a child: a map that cosmo does not track is where slackmap()
// looks first. The kernel must refuse the guard page of the stack there,
// and the map must keep each page and its data. A lost page stops the
// child with SIGSEGV. 0: pass, 1: fail, 2: the map is not possible.
static int FlixmapChild(void) {
  size_t page = getpagesize(), stacksize = 65536, guardsize = page;
  size_t need = guardsize + stacksize, lost = 0;
  void *v;
  cosmo_stack_clear();
  char *want = __maps.guard.addr - need;
  char *other = __sys_mmap(want, need, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS | 0x100000, -1, 0, 0);
  if (other != want) return 2;
  memset(other, 7, need);
  if (cosmo_stack_alloc(&stacksize, &guardsize, &v)) return 1;
  char *stack = v;
  for (size_t i = 0; i < need; i += page)
    if (other[i] != 7) ++lost;
  if (lost || Overlaps(stack - guardsize, guardsize + stacksize, other, need)) return 1;
  if (cosmo_stack_free(stack, stacksize, guardsize)) return 1;
  cosmo_stack_clear();
  return other[0] != 7;
}

// C45, in a child: a map in the estimate of the main stack, and a map
// below the guard region of the main stack (as the program image). The
// stack must not cover the map below: at the free of the stack, munmap()
// of the region removes it. 0: pass, 1: fail, 2: the maps are not
// possible.
static int StackOverlapChild(void) {
  size_t size = 65536, stacksize = 2 * 1024 * 1024, guardsize = getpagesize();
  void *v;
  cosmo_stack_clear();
  char *want_inside = __maps.stack.addr + size;
  char *inside = mmap(want_inside, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (inside != want_inside) return 2;
  char *want_below = __maps.guard.addr - 2 * size;
  char *below = mmap(want_below, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (below != want_below) return 2;
  memset(below, 7, size);
  if (cosmo_stack_alloc(&stacksize, &guardsize, &v)) return 1;
  char *stack = v;
  if (Overlaps(stack - guardsize, guardsize + stacksize, below, size) ||
      Overlaps(stack - guardsize, guardsize + stacksize, inside, size))
    return 1;
  if (cosmo_stack_free(stack, stacksize, guardsize)) return 1;
  cosmo_stack_clear();
  return below[0] != 7;
}

static void CheckStackMaps(void) {
  const char *keep = "C45 the stack of a thread does not unmap a map that cosmo does not track";
  const char *cover = "C45 the stack of a thread does not cover the maps below a map in the main stack";
  if (!UsesSlackmap(2 * 1024 * 1024)) {
    Skip(keep, "Linux only, with RLIMIT_STACK of 2 MiB or more");
    Skip(cover, "Linux only, with RLIMIT_STACK of 2 MiB or more");
    return;
  }
  int rc = Child(FlixmapChild);
  if (rc == 2)
    Skip(keep, "the map is not possible");
  else
    Check(keep, rc == 0);
  rc = Child(StackOverlapChild);
  if (rc == 2)
    Skip(cover, "the maps are not possible");
  else
    Check(cover, rc == 0);
}

// C51: the loader of macOS arm64 starts itself again when a part of the
// addresses of the program is in use, and counts the tries in a variable.
// The children of the program inherit the variable, so the count must
// not stay in it.
static void CheckLoaderTries(void) {
  const char *tries = getenv("APE_LOADER_TRIES");
  if (!IsXnuSilicon()) {
    Skip("C51 the loader clears its count of the tries", "only macOS arm64 has this loader");
    return;
  }
  printf("  APE_LOADER_TRIES is %s\n", tries ? tries : "not set");
  Check("C51 the loader clears its count of the tries", !tries || !atoi(tries));
}

// C58: the store buffer test of the atomic operations for a CPU with no
// LSE. Thread a sets x with an acquire compare-and-swap, then reads y.
// Thread b does the same with y and x. When each thread reads 0, the
// store of a thread came after its load. The C standard permits this, but
// the LSE instructions do not show it, and the scheduler of Erlang/OTP
// loses a wakeup then. The libc has a function for each size, so the test
// runs with 4 bytes and with 8 bytes.
#ifdef __aarch64__
extern bool __aarch64_have_lse_atomics;
static _Alignas(64) atomic_int sb_x4;
static _Alignas(64) atomic_int sb_y4;
static _Alignas(64) atomic_long sb_x8;
static _Alignas(64) atomic_long sb_y8;
static _Alignas(64) atomic_long sb_go;
static _Alignas(64) atomic_int sb_done;
static long sb_a, sb_b;
static bool sb_wide;
#define SB_ROUNDS 2000000

static void *SbSide(void *arg) {
  for (long i = 1; i <= SB_ROUNDS; ++i) {
    for (int k = 1; atomic_load_explicit(&sb_go, memory_order_acquire) != i; ++k)
      if (!(k % 1000)) sched_yield();
    long seen;
    if (sb_wide) {
      long expect = 0;
      atomic_compare_exchange_strong_explicit(arg ? &sb_x8 : &sb_y8, &expect, 1,
                                              memory_order_acquire, memory_order_acquire);
      seen = atomic_load_explicit(arg ? &sb_y8 : &sb_x8, memory_order_relaxed);
    } else {
      int expect = 0;
      atomic_compare_exchange_strong_explicit(arg ? &sb_x4 : &sb_y4, &expect, 1,
                                              memory_order_acquire, memory_order_acquire);
      seen = atomic_load_explicit(arg ? &sb_y4 : &sb_x4, memory_order_relaxed);
    }
    *(arg ? &sb_a : &sb_b) = seen;
    atomic_fetch_add_explicit(&sb_done, 1, memory_order_release);
  }
  return 0;
}

// Gives the number of the rounds where each thread read 0.
static long StoreBuffer(bool wide) {
  pthread_t a, b;
  long both = 0;
  sb_wide = wide;
  atomic_store(&sb_go, 0);
  if (pthread_create(&a, 0, SbSide, (void *)1) || pthread_create(&b, 0, SbSide, 0)) exit(99);
  for (long i = 1; i <= SB_ROUNDS; ++i) {
    atomic_store(&sb_x4, 0);
    atomic_store(&sb_y4, 0);
    atomic_store(&sb_x8, 0);
    atomic_store(&sb_y8, 0);
    atomic_store(&sb_done, 0);
    atomic_store_explicit(&sb_go, i, memory_order_release);
    for (int k = 1; atomic_load_explicit(&sb_done, memory_order_acquire) != 2; ++k)
      if (!(k % 1000)) sched_yield();
    both += !sb_a && !sb_b;
  }
  pthread_join(a, 0);
  pthread_join(b, 0);
  return both;
}
#endif

static void CheckAtomics(void) {
#ifdef __aarch64__
  bool lse = __aarch64_have_lse_atomics;
  __aarch64_have_lse_atomics = false;
  long both4 = StoreBuffer(false);
  long both8 = StoreBuffer(true);
  __aarch64_have_lse_atomics = lse;
  printf("  each thread read 0 in %ld (4 bytes) and %ld (8 bytes) of %d rounds\n", both4, both8,
         SB_ROUNDS);
  Check("C58a an atomic operation of 4 bytes without LSE has the order of LSE", !both4);
  Check("C58b an atomic operation of 8 bytes without LSE has the order of LSE", !both8);
#else
  Skip("C58 an atomic operation without LSE has the order of LSE", "only aarch64 has LSE");
#endif
}

int main(int argc, char *argv[]) {
  setvbuf(stdout, 0, _IONBF, 0);
  if (argc > 1 && !strcmp(argv[1], "arguments")) return !SameArguments(argv);
  if (argc > 1 && !strcmp(argv[1], "execve")) {
    execl(GetProgramExecutableName(), "fixes.com", "exit", (char *)0);
    return 1;
  }
  if (argc > 1 && !strcmp(argv[1], "exit")) {
    usleep((argc > 2 ? atoi(argv[2]) : 300) * 1000);
    return 42;
  }
  if (argc > 2 && !strcmp(argv[1], "steps")) {
    // A process of a chain that waits with no end (C104) must not stay.
    alarm(20);
    return RunSteps(argv[2]);
  }
  if (argc > 1 && !strcmp(argv[1], "many")) return ExecWithManyFiles();
  if (argc > 2 && !strcmp(argv[1], "stdio")) return WriteStdio(argv[2]);
  if (argc > 2 && !strcmp(argv[1], "ids")) return WriteIds(argv[2], argc > 3 ? atoi(argv[3]) : 0);
  if (argc > 1 && !strcmp(argv[1], "stat")) return StatInput();
  if (argc > 1 && !strcmp(argv[1], "input")) return ReadInput();
  if (argc > 1 && !strcmp(argv[1], "long")) {
    // The long check of C75: 75 minutes. The arguments PART and MARGIN,
    // in seconds, make a short run that checks the check.
    CheckLongWait(argc > 2 ? atol(argv[2]) : 4295, argc > 3 ? atol(argv[3]) : 55);
    printf("%s\n", failures ? "the long check failed" : "the long check passed");
    return failures;
  }
  CheckArguments();
  CheckExecve();
  CheckSelectMany();
  CheckSelectLarge();
  CheckPollWait();
  CheckSelectReset();
  CheckRmdir();
  CheckMkdirDots();
  CheckUnlock();
  CheckSocketError();
  CheckOpenpt();
  CheckForeignMemory();
  CheckHiddenFile();
  CheckConsole();
  CheckConsoleOfExecve();
  CheckFirstChild();
  CheckInterruptedWait();
  CheckGrandchild();
  CheckIds();
  CheckPosition();
  CheckForeignKill();
  CheckAppend();
  CheckForeignFile();
  CheckManyFiles();
  CheckTlsFlags();
  CheckEmptyDatagram();
  CheckCloseRace();
  CheckPledge();
  CheckPledgeLevels();
  CheckUnveil();
  CheckDeadline();
  CheckSignalWait();
  CheckJump();
  CheckGarble();
  CheckFarDeadline();
  CheckCrash();
  CheckMainStackVdso();
  CheckStackMaps();
  CheckAtomics();
  CheckLoaderTries();
  printf("%s\n", failures ? "some checks failed" : "all checks passed");
  return failures;
}
