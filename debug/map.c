// Does Windows refuse to shorten a file while a process maps it?
#include <cosmo.h>
#include <signal.h>
#include <stdbool.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "libc/nt/createfile.h"
#include "libc/nt/enum/accessmask.h"
#include "libc/nt/enum/creationdisposition.h"
#include "libc/nt/enum/filemapflags.h"
#include "libc/nt/enum/filesharemode.h"
#include "libc/nt/enum/pageflags.h"
#include "libc/nt/files.h"
#include "libc/nt/memory.h"
#include "libc/nt/runtime.h"
#include "libc/calls/sig.internal.h"

static int Shorten(int pid) {
  char16_t path[128];
  __sig_process_path(path, pid);
  int64_t h = CreateFile(path, kNtGenericRead | kNtGenericWrite, kNtFileShareRead | kNtFileShareWrite, 0, kNtOpenExisting, 0, 0);
  if (h == -1) return -(int)GetLastError();
  SetFilePointerEx(h, 4, 0, 0);
  int e = SetEndOfFile(h) ? 0 : GetLastError();
  if (!e) {
    SetFilePointerEx(h, 8, 0, 0);
    SetEndOfFile(h);
  }
  CloseHandle(h);
  return e;
}

int main(int argc, char *argv[]) {
  setvbuf(stdout, 0, _IONBF, 0);
  if (argc > 2) return Shorten(atoi(argv[2])) == 1224 ? 24 : 1;
  if (argc > 1) return sleep(atoi(argv[1])), 0;
  int ws, spawns = 0;
  char b[32];
  atomic_ulong *m = __sig_map_process(12345, kNtOpenAlways);
  printf("this process maps it:          %d\n", Shorten(12345));
  snprintf(b, sizeof(b), "%d", 12345);
  char *t[] = {"map.com", "test", b, 0};
  pid_t pid;
  posix_spawn(&pid, GetProgramExecutableName(), 0, 0, t, environ);
  waitpid(pid, &ws, 0);
  printf("another process asks:          status %#x (0x1800 is refused)\n", ws);
  UnmapViewOfFile(m);
  printf("no process maps it:            %d\n", Shorten(12345));
  printf("this program itself:           %d\n", Shorten(getpid()));
  char *a[] = {"map.com", "3", 0};
  posix_spawn(&pid, GetProgramExecutableName(), 0, 0, a, environ);
  usleep(1000000);
  printf("a child that runs (the parent may map it too): %d\n", Shorten(pid));
  kill(pid, SIGKILL);
  waitpid(pid, &ws, 0);
  printf("the child after SIGKILL:       %d\n", Shorten(pid));
  char *c[] = {"cmd.exe", "/c", "ping -n 3 127.0.0.1 >nul", 0};
  posix_spawnp(&pid, "cmd.exe", 0, 0, c, environ);
  usleep(1000000);
  printf("a child cmd.exe that runs:     %d\n", Shorten(pid));
  waitpid(pid, &ws, 0);
  printf("a child cmd.exe that ended:    %d\n", Shorten(pid));
  return spawns;
}
