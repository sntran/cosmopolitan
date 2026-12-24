// Faults of docs/UPSTREAM.md of BEAM.com that the fork does not patch.
#define _GNU_SOURCE
#include <stdbool.h>
#include <cosmo.h>
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fenv.h>
#include <math.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include "libc/dce.h"
int seccomp(unsigned, unsigned, void *);
#include "libc/calls/syscall-sysv.internal.h"
#define memfd_create sys_memfd_create
#ifndef MFD_CLOEXEC
#define MFD_CLOEXEC 1
#endif
#define SKIP 77
static long ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static int tcp(int p[2]) {
  struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
  socklen_t n = sizeof a; int l = socket(AF_INET, SOCK_STREAM, 0);
  if (bind(l, (void *)&a, n) || listen(l, 1) || getsockname(l, (void *)&a, &n)) return 1;
  p[0] = socket(AF_INET, SOCK_STREAM, 0);
  if (connect(p[0], (void *)&a, n)) return 1;
  p[1] = accept(l, 0, 0); close(l); return p[1] == -1;
}
static int c34(void) {
  long pg = sysconf(_SC_PAGESIZE); char d[64];
  char *m = mmap(0, 2 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (mprotect(m + pg, pg, PROT_NONE)) return SKIP;
  memset(m, 'a', pg); volatile size_t n = 8; strncpy(d, m + pg - n, n); return d[7] != 'a';
}
static int c37(void) {
  if (dup2(1, 50) != 50) return SKIP;
  closefrom(40); return fcntl(50, F_GETFD) != -1;
}
static int c53(void) {
  struct sockaddr_un a = {AF_UNIX}; char d[] = "/tmp/xXXXXXX";
  if (!mkdtemp(d) || chdir(d)) return SKIP;
  strcpy(a.sun_path, "s"); int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd == -1) return SKIP;
  int rc = bind(fd, (void *)&a, offsetof(struct sockaddr_un, sun_path) + 2);
  if (rc) printf("  %s\n", strerror(errno));
  unlink("s"); chdir("/"); rmdir(d); return rc != 0;
}
static int c56(void) {
  if (!IsLinux()) return SKIP;
  char *argv[] = {"true", 0}, *envp[] = {0}, buf[65536]; ssize_t n;
  int in = open("/bin/true", O_RDONLY), fd = memfd_create("t", MFD_CLOEXEC);
  if (in == -1 || fd == -1) return SKIP;
  while ((n = read(in, buf, sizeof buf)) > 0) write(fd, buf, n);
  fexecve(fd, argv, envp); printf("  %s\n", strerror(errno)); return 1;
}
static int c60(void) {
  int p[2]; static char b[1 << 20]; if (tcp(p)) return SKIP;
  fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
  for (int i = 0; i < 64; i++) if (send(p[0], b, sizeof b, 0) == -1) return errno != EAGAIN;
  return 1;
}
static int c65(void) {
  int p[2]; static char b[200000]; char r[65536]; ssize_t n; if (tcp(p)) return SKIP;
  struct linger l = {1, 10}; setsockopt(p[0], SOL_SOCKET, SO_LINGER, &l, sizeof l);
  if (!fork()) { close(p[0]); usleep(300000); long all = 0; while ((n = read(p[1], r, sizeof r)) > 0) all += n; _exit(all != sizeof b); }
  close(p[1]); send(p[0], b, sizeof b, 0); close(p[0]); int s; wait(&s); return !WIFEXITED(s) || WEXITSTATUS(s);
}
static int c67(void) {
  long t = ms(); for (int i = 0; i < 100; i++) { struct timeval v = {0, 1000}; select(0, 0, 0, 0, &v); }
  t = ms() - t; printf("  100 waits of 1 ms with select(): %ld ms\n", t); return t > 800;
}
static int c81(void) {
  struct { fenv_t env; long after[4]; } x; memset(&x, 0, sizeof x); fegetenv(&x.env);
  printf("  sizeof(fenv_t) %zu, after it: %lx %lx %lx\n", sizeof x.env, x.after[0], x.after[1], x.after[2]);
  return x.after[0] || x.after[1] || x.after[2];
}
static int c82(void) {
  volatile long double v = 2.5L; long double w; long double a = strtold("1.5", 0), f = modfl(v, &w);
  printf("  strtold(1.5) %d, modfl(2.5) %d\n", a == 1.5L, f == .5L && w == 2); return a != 1.5L || f != .5L || w != 2;
}
static int c83(void) { long double x = 0; int n = sscanf("2.5", "%Lf", &x); return n != 1 || x != 2.5L; }
static int c84a(void) { return wcstod(L"1.5", 0) != 1.5; }
static int c84b(void) { wchar_t b[16]; return swprintf(b, 16, L"%d", 42) != 2 || wcscmp(b, L"42"); }
static void *fpu(void *a) { volatile long double x = 1e18L + .5L, y = 1, z = 3; *(int *)a = y / z == 1.0L / 3.0L && truncl(x) == 1e18L; return 0; }
static int c85(void) {
#ifdef __x86_64__
  int main_ok, thread_ok; pthread_t t; fpu(&main_ok); pthread_create(&t, 0, fpu, &thread_ok); pthread_join(t, 0);
  printf("  1.0L / 3 with 64 bits: main thread %d, other thread %d\n", main_ok, thread_ok); return !main_ok || !thread_ok;
#else
  return SKIP;
#endif
}
static int c54(void) {
  struct stat st; char d[] = "/tmp/yXXXXXX"; if (!mkdtemp(d) || chdir(d)) return SKIP;
  mkdir("priv", 0700); mkdir("lib", 0700);
  if (symlink("../priv", "lib/priv")) { printf("  symlink: %s\n", strerror(errno)); return SKIP; }
  int rc = stat("lib/priv", &st) || !S_ISDIR(st.st_mode); if (rc) printf("  stat: %s\n", strerror(errno)); return rc;
}
static int c28(void) { int rc = chown("/tmp", -1, -1); if (rc) printf("  %s\n", strerror(errno)); return rc && errno == ENOSYS; }
static int c48(void) {
  if (!IsLinux()) return SKIP;
  unsigned a = 0x7fff0000; int rc = seccomp(2, 0, &a); /* SECCOMP_GET_ACTION_AVAIL */
  if (rc) printf("  %s\n", strerror(errno)); return rc != 0;
}
static const struct { const char *what; int (*f)(void); } T[] = {
  {"C28 chown() with no owner and no group", c28}, {"C34 strncpy() reads at most n bytes", c34},
  {"C37 closefrom()", c37}, {"C48 seccomp()", c48}, {"C53 bind() of a Unix socket with a short path", c53},
  {"C54 symlink() to a directory, relative to the link", c54}, {"C56 fexecve() of an ELF memfd with FD_CLOEXEC", c56},
  {"C60 send() on a non-blocking socket does not block", c60}, {"C65 close() with SO_LINGER sends the end", c65},
  {"C67 a wait of 1 ms", c67}, {"C81 fegetenv() writes only its fenv_t", c81}, {"C82 strtold() and modfl()", c82},
  {"C83 sscanf() with %Lf", c83}, {"C84 wcstod()", c84a}, {"C84 swprintf()", c84b}, {"C85 the FPU of a thread", c85},
};
int main(void) {
  setvbuf(stdout, 0, _IONBF, 0); int bad = 0;
  for (size_t i = 0; i < sizeof T / sizeof *T; i++) {
    int s = 0, pid = fork(); if (!pid) { alarm(10); _exit(T[i].f()); }
    waitpid(pid, &s, 0); int ok = WIFEXITED(s) && !WEXITSTATUS(s), skip = WIFEXITED(s) && WEXITSTATUS(s) == SKIP;
    printf("%s: %s", ok ? "PASS" : skip ? "SKIP" : "FAIL", T[i].what);
    if (WIFSIGNALED(s)) printf(" (signal %d)", WTERMSIG(s));
    puts(""); bad += !ok && !skip;
  }
  printf("%d fail\n", bad); return 0;
}
