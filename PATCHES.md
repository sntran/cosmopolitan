# The patches of this fork

This fork of [jart/cosmopolitan](https://github.com/jart/cosmopolitan)
keeps fixes that the projects of its owner need, such as
[BEAM.com](https://github.com/sntran/BEAM.com) and
[tailwind.com](https://github.com/sntran/tailwind.com). Other projects
can use them too.

- The branch `master` is an exact copy of `jart/cosmopolitan`. Do not
  commit to it.
- The branch `main` is the tag `5.1.0` of upstream, with one commit for
  each change of the tables below.
- Each release `5.1.0-patched.N` has `cosmocc-5.1.0-patched.N.zip`: the
  official cosmocc 5.1.0 with the libc, the tools, the loaders and the
  headers of `main`.

The C-numbers are the entries of
[docs/UPSTREAM.md](https://github.com/sntran/BEAM.com/blob/main/docs/UPSTREAM.md)
of BEAM.com, with the symptom, the cause and the measurements of each
fault.

## Use the patched cosmocc

1. Download `cosmocc-5.1.0-patched.N.zip` and `SHA256SUMS` from the
   releases of this repository.
2. Check the file:

   ```sh
   sha256sum -c SHA256SUMS
   gh attestation verify cosmocc-5.1.0-patched.N.zip --repo sntran/cosmopolitan
   ```

3. Use it as cosmocc 5.1.0. The compilers are the compilers of the
   official release.

Caution: on macOS arm64, the shell header of an APE file compiles the
loader `ape-m1.c` only when `$TMPDIR/.ape-1.10` or `~/.ape-1.10` does
not exist. A Mac that ran an older APE file keeps the old loader there.
Remove these files once. The old loader does not have the fix C51, and
it does not give the libc the functions that the fix C73 needs.

### Windows on ARM64

The file `bin/ape-arm64.exe` is the native loader of Windows on ARM64.
It runs the aarch64 half of an APE file as native code:

```sh
ape-arm64.exe PROGRAM [ARGUMENTS]
```

Windows starts an APE file as its x86_64 half, under the x64 emulation.
A program that wants its native half on Windows on ARM64 puts the loader
in its zip, and its x86_64 half starts the loader with its own path.
`TryNativeArm64()` of `tool/cosmocc/check/hello.c` shows how.

## The changes

### Commits of upstream after 5.1.0

| Commit | Systems | C-number |
|---|---|---|
| Use RX instead X permission on APE loader .text | Linux on Rosetta | C49 |
| Fix race in close() with vfork() | All | |
| Save flags in tls helpers | x86_64 | C109 |
| Handle zero i/o case with winsock | Windows | C110 |
| Use O_NOCTTY on forkpty() appropriately | All | |
| Fix pledge() cpath and setsockopt() filters on Linux | Linux | C113 |

### Fixes that upstream does not have

The column "Branch" names the branch of this repository with the same
fix for `master`, or the pull request to `jart/cosmopolitan`.

| Commit | Systems | C-number | Branch |
|---|---|---|---|
| Fix thread stacks clobbering other memory on Linux | Linux | C45 | `fix/stack-clobber` |
| Fix backslashes before quotes in Windows command lines | Windows | C86 | `fix/nt-backslash-quote` |
| Fix sigsetjmp() clobbering x19 on aarch64 | aarch64 | C72 | `fix/sigsetjmp-x19` |
| Fix lrintl() crash on x86-64 | x86_64 | C81 | [#1555](https://github.com/jart/cosmopolitan/pull/1555), merged |
| Support short unix socket addresses | All | C53 | `fix/short-unix-address` |
| Fix overread in strncpy() and stpncpy() | All | C34 | `fix/strncpy-overread` |
| Fix seccomp() system call number on aarch64 | Linux aarch64 | C48 | `fix/arm64-seccomp` |
| Fix modfl() on aarch64 | aarch64 | C82 | `fix/arm64-modfl` |
| Fix select() setting bits nobody asked for on Windows | Windows | C63 | `fix/nt-select-bits` |
| Fix execve() on Windows when the parent isn't cosmo | Windows | C87 | [#1554](https://github.com/jart/cosmopolitan/pull/1554), merged |
| Fix fixupobj changing code after the end of a section | aarch64 | | `fix/fixupobj-end` |
| Fix windowsesque.h for C17 and C++ programs | All | | `fix/windowsesque` |
| Fix netinet/in_systm.h for C++ programs | All | | `fix/in-systm-cxx` |
| Make unveil() "c" control the removal of files on Linux | Linux | C50 | [#1536](https://github.com/jart/cosmopolitan/pull/1536) |
| Permit socket buffer options in pledge("inet") on Linux | Linux | C47 | |
| Permit packet options of a socket in pledge("inet") on Linux | Linux | C113 | |
| Limit each wait of a crash report | All | C76 | |
| Fix futex timeouts on macOS | macOS | C69, C75 | |
| Permit more than FD_SETSIZE fds in select(), except on Windows | All but Windows | C78 | |
| Check that the addresses of a program are free on macOS arm64 | macOS arm64 | C51, C57 | |
| Fix bounds of the main stack when the vdso is below it | Linux on Rosetta | C45 | |
| Fix poll() using a whole CPU with more than 63 fds on Windows | Windows | C62 | |
| Wait for any count of sockets with one WSAPoll() on Windows | Windows | C61 | |
| Give signal handlers the thread pointer on aarch64 | aarch64 | C73 | |
| Order atomics without LSE like LSE atomics on aarch64 | aarch64 without LSE | C58 | |
| Fix heap corruption after cosmo_dlopen() on Linux | Linux | | `fix/foreign-malloc` |
| Fix close() failing with EBADF when threads open files | All but Windows | C25 | `fix/close-race` |
| Fix mkdir("foo/..") failing with EILSEQ | All | C89 | `fix/evil-path` |
| Fix cosmocc failing when -MQ is passed | All | C91 | `fix/tlscc-mq` |
| Fix getifaddrs() failing on Linux without IPv6 | Linux | C92 | `fix/getifaddrs-ipv6` |
| Fix std::remove_extent_t in function templates | All | C93 | `fix/libcxx-remove-extent` |
| Fix SO_ERROR not having Linux errno numbers | All but Linux | C94 | `fix/getsockopt-error` |
| Fix pthread_mutex_unlock() writing after unlock | All | C95 | `fix/mutex-unlock` |
| Fix posix_openpt() failing on FreeBSD | FreeBSD | C98 | `fix/openpt-freebsd` |
| Fix read() and write() failing on foreign memory | All but OpenBSD | C99 | `fix/foreign-memory` |
| Fix files staying hidden after rename() on Windows | Windows | C100 | `fix/hidden-files` |
| Fix PowerShell exiting immediately on Windows | Windows | C102 | `fix/console-programs` |
| Fix execve() programs losing their console on Windows | Windows | C103 | `fix/console-programs` |
| Fix waitpid() hanging forever on Windows | Windows | C104 | `fix/wait4-windows` |
| Fix interrupted waitpid() losing its child on Windows | Windows | C105 | `fix/wait4-windows` |
| Fix fork() failing with EAGAIN on Windows | Windows | C106 | `fix/fork-tables` |
| Fix stdio of programs launched by foreign shells on Windows | Windows | C107 | |
| Fix execve() mixing up stdio handles on Windows | Windows | C108 | |
| Fix empty datagrams not being sent on Windows | Windows | C110 | |
| Fix programs of cmd.exe having the same pid on Windows | Windows | C111 | |
| Fix fstat() moving the file pointer of cmd.exe on Windows | Windows | C112 | |
| Fix kill() of foreign programs on Windows | Windows | C114 | |
| Fix `prog >>file` overwriting file in cmd.exe on Windows | Windows | C115 | |
| Let foreign programs use our files for stdio on Windows | Windows | C116 | |

### The changes for Windows on ARM64

| Commit | C-number |
|---|---|
| Add a Windows layer to the aarch64 libc | C58 |
| Add ape-arm64.exe, the native loader of Windows on ARM64 | C58 |

The commit "Build and check the patched cosmocc in CI" adds this file,
the workflow `.github/workflows/cosmocc.yml`, and the checks of
`tool/cosmocc/check`. It also removes the workflows of upstream that do
not apply to this fork: the nightly build of cosmocc and the labels of
pull requests.

### Changes of the 4.0.2 branch that are not here

Upstream repaired these faults itself:

- C61: select() of more than 128 fds on Windows failed.
- C64: close() of a written file on Windows flushed the disk.
- C68: rmdir() of a directory with a file on Windows took 2 seconds.
- C71: a signal ended a semaphore wait on NetBSD.

### Changes that are not here yet

BEAM.com has workarounds in its own code for these faults of the libc.
A fix in this fork can replace them:

- C60: send() on a non-blocking socket blocks on Windows. Upstream does
  this on purpose, because poll() can report a socket that is not ready.
- C84: wcstod(), wcstof(), wcstold() and swprintf() stop the program.

## The checks

The workflow builds cosmocc and runs these checks on Linux (x86_64 and
aarch64), macOS (arm64 and x86_64), Windows x64, Windows on ARM64, and
NetBSD:

- `tool/cosmocc/check/hello.c`: 19 checks of the libc (not on NetBSD).
  On Windows on ARM64, the aarch64 half runs with the loader of its zip.
- `tool/cosmocc/check/fixes.c`: checks of the changes that a program can
  see. On Windows on ARM64, both halves run.
- `tool/cosmocc/check/headers.sh`: each public header compiles alone, as
  C17 and as C++17 (only on the build host).
- The unit tests of the changes in `test/libc`. The variable `TESTS` of
  the workflow names them. On Windows on ARM64, the x86_64 tests run.
  `execve_test` runs only on Windows x64.

The job `check-official` runs `fixes.c` with the libc of the official
cosmocc. The checks that the job names must fail there: a check that
passes with the official libc does not show its fault.

The fault of C75 shows only after 71.6 minutes. `fixes.com long` is the
long check of C75: it runs for 75 minutes. The workflow runs it on macOS
only from "Run workflow" with the input "long". There, it must fail with
the libc of the official cosmocc and pass with the libc of this branch.

To run a unit test on Linux x86_64:

```sh
make -j4 o//test/libc/intrin/stack_test
o//test/libc/intrin/stack_test
```

## Make a release

1. Merge the pull request into `main`, and wait for the workflow
   "Patched cosmocc" on `main` to pass.
2. Start the release in one of two ways:
   - In the browser: open "Actions", then "Patched cosmocc", then "Run
     workflow". Select the branch `main`, and type the version
     `5.1.0-patched.N` in the field "release".
   - With git: push the tag `5.1.0-patched.N` on that commit of `main`.
3. The workflow builds cosmocc again, runs the checks, and publishes the
   release. A run by hand makes the tag on the commit of the run. It
   refuses a version that is not `5.1.0-patched.N`, a tag that exists,
   and a branch other than `main`.

Caution: the workflow publishes a release for each tag that matches
`*-patched.*`. Push such a tag only on a commit of `main`.

Caution: do not merge into `main` while a release runs. When the merge
changes a workflow file, GitHub refuses the tag of the older commit, and
the release does not end.

## Send a change upstream

1. Make the branch `fix/TOPIC` from `master`.
2. Apply the commit of `main` (`git cherry-pick`), and change it for the
   source of `master`.
3. Open a pull request from `fix/TOPIC` to `jart/cosmopolitan`.
4. Write the number of the pull request in the table above.

## Take a new release of upstream

1. Synchronize `master` with `jart/cosmopolitan` ("Sync fork" on
   GitHub).
2. Make the branch `release/VERSION` from the new tag of upstream.
3. Apply each commit of `main` in order (`git cherry-pick`). Drop a
   commit that upstream already has, and change a commit that does not
   apply.
4. Change `COSMOCC_BASE` and `COSMOCC_BASE_SHA256` in
   `.github/workflows/cosmocc.yml`, and the versions of this file.
5. Start the workflow "Patched cosmocc" on that branch, and wait for it
   to pass.
6. Rename the branch `main` to the old version, for example `4.0.2`.
   Then rename `release/VERSION` to `main`. Both are in the settings of
   the repository on GitHub.
