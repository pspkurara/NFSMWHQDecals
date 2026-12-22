# Startup thread-freeze coordination

HQ Decals and several other Most Wanted mods may install hooks from separate
threads. Suspending the same game's threads at the same time can stall both
installers. This vendored MinHook recognizes one process-local named freeze
lock. The lock brackets thread enumeration, suspension and resumption, not
the in-game draw path. This project does not change an effect, shader or INI.

Failure to obtain the lock must not fall through into the original unlocked
freeze. A failed lock returns MH_ERROR_FREEZE_LOCK before thread enumeration
or patching. A pending queue and previously enabled hooks are unchanged on
this error. During HQ Decals startup none of this module's hooks have been
enabled at that point, so this installation leaves native drawing in place
and records the reason. We do not try to start or stop the game in the tests.

A participating module still needs to respect the same lock and its failure
result. This cannot coordinate an unmodified third-party module that suspends
threads without the lock. It is not a recovery method for abruptly terminated
threads or external debuggers. It addresses concurrent cooperative installs,
not runtime freezes elsewhere in the game.

## Win32 verification

Build Release and run CTest from a separate checkout:

    cmake -S . -B build -A Win32
    cmake --build build --config Release
    ctest --test-dir build -C Release --output-on-failure

The tests run MinHook against two local test functions in a disposable
process. They pin native output and entry bytes while another worker owns
the actual named mutex or the mutex cannot be created. They test queue
retry after release, single and grouped enables, disable, remove, and uninitialization
paths, and restoration. Tests use a short bounded wait; the build of the ASI
keeps the normal startup wait. This does not claim a game visual test.
