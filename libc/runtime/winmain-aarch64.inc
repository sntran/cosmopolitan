// Start code of Windows on ARM64, for libc/runtime/winmain.greg.c
//
// The native loader ape-arm64.exe maps the aarch64 half of the program.
// It calls _start() with _HOSTWINDOWS in x3, and with this struct in x15.
// The functions below do the work that WinMain() and WinInit() do on
// x86-64. Keep them the same.

struct WinLib {
  uint32_t magic;
  uint32_t version;
  void *(*LoadLibraryA)(const char *);
  void *(*GetProcAddress)(void *, const char *);
};

// see .imp in ape/idata.internal.h
struct NtImp {
  void *slot;
  const char *fn;
  const char *dll;
};

extern struct NtImp __ntimp_start[] __attribute__((__weak__));
extern struct NtImp __ntimp_end[] __attribute__((__weak__));
extern char ape_stack_vaddr[] __attribute__((__weak__));

void cosmo(long *, void *, char *, int, long *) wontreturn;
int __stack_call(long *, void *, char *, long,
                 void (*)(long *, void *, char *, long), long);

static char *g_winstack;
static struct WinArgs g_winargs;

static bool SameStr(const char *a, const char *b) {
  while (*a && *a == *b)
    ++a, ++b;
  return *a == *b;
}

// fills each import slot of the program
//
// the slot of a function that its dll does not have stays zero
static void WinImports(struct WinLib *lib) {
  void *h = 0;
  const char *dll = 0;
  for (struct NtImp *p = __ntimp_start; p < __ntimp_end; ++p) {
    if (!dll || !SameStr(dll, p->dll))
      h = lib->LoadLibraryA((dll = p->dll));
    p->slot = h ? lib->GetProcAddress(h, p->fn) : 0;
  }
}

// lets the thread use each stack
//
// windows compares the stack pointer with the limits in the teb, e.g.
// when a handler changes the context of an exception. a signal handler
// can run on another stack, and siglongjmp() can leave it, so permit
// each address of the user space. x18 points to the teb
static void PermitEachStack(void) {
  register char **teb asm("x18");
  asm volatile("" : "=r"(teb));
  teb[1] = (char *)0x7ffffffe0000;  // StackBase
  teb[2] = (char *)0x10000;         // StackLimit
}

// does the work that is the same for a new process and a fork
static void WinStart(struct WinLib *lib) {
  WinImports(lib);
  __sig_wipe();
  struct NtSystemInfo si;
  __imp_GetSystemInfo(&si);
  __pagesize = si.dwPageSize;
  __gransize = si.dwAllocationGranularity;
  __imp_AddVectoredExceptionHandler(true, (void *)OnEarlyWinCrash);
  if (_weaken(sys_clock_nanosleep_nt_init))
    _weaken(sys_clock_nanosleep_nt_init)();
  PermitEachStack();
}

static void WinReenter(long *sp, void *lib, char *exename, long os) {
  cosmo(sp, lib, exename, os, 0);
}

// makes the stack of the main thread, and calls cosmo() again on it
//
// the loader started us on its own stack. that stack is near memory of
// windows which the memory manager does not know
void __winstack_aarch64(long *sp, void *lib, char *exename) {
  static bool once;
  if (once)
    return;
  once = true;
  WinStart(lib);
  char *stackaddr = ape_stack_vaddr;
  size_t stacksize = GetStaticStackSize();
  if (!__imp_VirtualAllocEx(GetCurrentProcess(), stackaddr, stacksize,
                            kNtMemReserve | kNtMemCommit,
                            ((intptr_t)ape_stack_prot & PROT_EXEC)
                                ? kNtPageExecuteReadwrite
                                : kNtPageReadwrite)) {
    PrintError("error: could not allocate the main stack\n");
    __imp_TerminateProcess(-1, 9);
  }
  uint32_t oldattr;
  __imp_VirtualProtectEx(GetCurrentProcess(), stackaddr, GetGuardSize(),
                         kNtPageReadwrite | kNtPageGuard, &oldattr);
  g_winstack = stackaddr;
  __stack_call(sp, lib, exename, _HOSTWINDOWS, WinReenter,
               (long)(stackaddr + stacksize));
  __builtin_unreachable();
}

// starts the child of fork()
//
// the loader calls this function in place of the program, when the
// variable _APE_FORK has its address. the parent wrote its memory into
// this process (see sys_fork_nt_parent)
void __winfork_aarch64(struct WinLib *lib) {
  WinStart(lib);
  __imp_SetEnvironmentVariableW(u"_APE_FORK", NULL);
  __builtin_longjmp(__winmain_jmpbuf, 1);
}

// turns c:\foo\bar into /c/foo/bar, as WinInit() does on x86-64
//
// the path of the program is an argument of the loader here, so it can
// also have the form c:/foo/bar
static void WinUnixPath(char *s, bool isprog) {
  if (IsAlpha(s[0]) && s[1] == ':' &&
      (s[2] == '\\' || (isprog && s[2] == '/'))) {
    s[1] = s[0];
    s[0] = '/';
    for (int i = 0; s[i]; ++i)
      if (s[i] == '\\')
        s[i] = '/';
  }
}

// gives cosmo() what the unix kernels put on the stack
void __winmain_aarch64(void *lib, char **inout_exename, int *out_argc,
                       char ***out_argv, char ***out_envp,
                       unsigned long **out_auxv) {
  struct CosmoPib *pib = __get_pib();
  struct WinArgs *wa = &g_winargs;

  // TODO(jart): do something better to save/restore this
  pib->rlimit[RLIMIT_NOFILE].rlim_cur = ~1024L;

  pib->launcher = WinGetLauncher();
  if ((pib->pid = WinGetPid(u"_COSMO_PID"))) {
    if (!(pib->sigpending = __sig_map_process(pib->pid, kNtOpenAlways)))
      pib->sigpending = &__fake_process_signals;
  } else {
    pib->pid = __generate_pid(&pib->sigpending);
  }
  if (!WinMainCwd(pib))
    __imp_TerminateProcess(-1, 9);
  atomic_store_explicit(pib->sigpending, 0, memory_order_release);
  if (_weaken(WinSockInit))
    _weaken(WinSockInit)();
  DeduplicateStdioHandles();

  // make console into utf-8 ansi/xterm style tty
  __imp_SetConsoleOutputCP(kNtCpUtf8);
  __imp_SetConsoleCP(kNtCpUtf8);
  for (int i = 0; i <= 2; ++i) {
    uint32_t m;
    intptr_t h = __imp_GetStdHandle(kNtStdio[i]);
    if (__imp_GetConsoleMode(h, &m)) {
      if (!i) {
        m |= kNtEnableMouseInput | kNtEnableWindowInput |
             kNtEnableProcessedInput;
      } else {
        m &= ~kNtDisableNewlineAutoReturn;
        m |= kNtEnableProcessedOutput | kNtEnableVirtualTerminalProcessing;
      }
      __imp_SetConsoleMode(h, m);
    }
  }

  if (_weaken(__maps_init))
    _weaken(__maps_init)();
  if (_weaken(__maps_stack))
    _weaken(__maps_stack)(g_winstack, __pagesize, GetGuardSize(),
                          GetStaticStackSize(), (intptr_t)ape_stack_prot);

  // define $TERM, $USER and $HOME if they're not already present
  if (!HasEnvironmentVariable(u"TERM"))
    __imp_SetEnvironmentVariableW(u"TERM", u"xterm-256color");
  uint32_t vsize = ARRAYLEN(wa->tmp16);
  if (!HasEnvironmentVariable(u"USER") &&
      __imp_GetUserNameW(&wa->tmp16, &vsize))
    __imp_SetEnvironmentVariableW(u"USER", wa->tmp16);
  uint32_t vlen;
  if (!HasEnvironmentVariable(u"HOME") &&
      (vlen = __imp_GetEnvironmentVariableW(u"HOMEDRIVE", wa->tmp16,
                                            ARRAYLEN(wa->tmp16))) <
          ARRAYLEN(wa->tmp16) &&
      (vlen += __imp_GetEnvironmentVariableW(u"HOMEPATH", wa->tmp16 + vlen,
                                             ARRAYLEN(wa->tmp16) - vlen)) <
          ARRAYLEN(wa->tmp16) &&
      vlen) {
    __imp_SetEnvironmentVariableW(u"HOME", wa->tmp16);
  }

  // the path of the program comes from the memory of the loader. the
  // child of fork() does not get that memory, so keep a copy
  static char exename[PATH_MAX];
  if (*inout_exename) {
    for (int i = 0; i < PATH_MAX - 1 && (*inout_exename)[i]; ++i)
      exename[i] = (*inout_exename)[i];
    WinUnixPath(exename, true);
    *inout_exename = exename;
  }

  // parse utf-16 command into utf-8 argv array in argument block
  // the first word is the loader, and the program starts at the second
  int argc = GetDosArgv(__imp_GetCommandLineW(), wa->argblock,
                        ARRAYLEN(wa->argblock), wa->argv, ARRAYLEN(wa->argv));
  char **argv = wa->argv;
  if (argc > 1)
    ++argv, --argc;
  for (int i = 0; argv[i]; ++i)
    WinUnixPath(argv[i], !i);

  // translate utf-16 win32 environment into utf-8 environment variables
  char16_t *env16 = __imp_GetEnvironmentStringsW();
  GetDosEnviron(env16, wa->envblock, ARRAYLEN(wa->envblock) - 8, wa->envp,
                ARRAYLEN(wa->envp) - 1);
  __imp_FreeEnvironmentStringsW(env16);

  *out_argc = argc;
  *out_argv = argv;
  *out_envp = wa->envp;
  *out_auxv = (unsigned long *)wa->auxv;
}
