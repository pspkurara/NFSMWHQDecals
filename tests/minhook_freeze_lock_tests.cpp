#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <thread>
#include "MinHook.h"

namespace {

using Target = int(__cdecl*)(int);
volatile int aOffset = 4;
volatile int bOffset = 7;
__declspec(noinline) int __cdecl TargetA(int x) { return x + aOffset; }
__declspec(noinline) int __cdecl TargetB(int x) { return x * 2 + bOffset; }
__declspec(noinline) int __cdecl DetourA(int x) { return 100 + x; }
__declspec(noinline) int __cdecl DetourB(int x) { return 200 + x; }
Target volatile callA = &TargetA;
Target volatile callB = &TargetB;

int checks = 0;
int failures = 0;

bool Check(bool ok, const char* what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", what);
    }
    return ok;
}

bool Status(MH_STATUS actual, MH_STATUS expected, const char* what) {
    if (actual != expected)
        std::fprintf(stderr, "  %s (expected %s)\n", MH_StatusToString(actual),
                     MH_StatusToString(expected));
    return Check(actual == expected, what);
}

struct Entry {
    unsigned char a[8];
    unsigned char b[8];
    Entry() {
        std::memcpy(a, reinterpret_cast<const void*>(&TargetA), sizeof a);
        std::memcpy(b, reinterpret_cast<const void*>(&TargetB), sizeof b);
    }
    bool Same() const {
        return std::memcmp(a, reinterpret_cast<const void*>(&TargetA), sizeof a) == 0 &&
               std::memcmp(b, reinterpret_cast<const void*>(&TargetB), sizeof b) == 0;
    }
};

bool Prepare() {
    return Status(MH_Initialize(), MH_OK, "initialize local MinHook copy") &&
        Status(MH_CreateHook(reinterpret_cast<void*>(&TargetA), reinterpret_cast<void*>(&DetourA), nullptr),
               MH_OK, "create test A") &&
        Status(MH_CreateHook(reinterpret_cast<void*>(&TargetB), reinterpret_cast<void*>(&DetourB), nullptr),
               MH_OK, "create test B");
}

struct WinHandle {
    HANDLE handle = nullptr;
    explicit WinHandle(HANDLE h) : handle(h) {}
    ~WinHandle() { if (handle) CloseHandle(handle); }
    WinHandle(const WinHandle&) = delete;
    WinHandle& operator=(const WinHandle&) = delete;
};

struct WindowsFreezeName {
    wchar_t name[48]{};
    WindowsFreezeName() {
        swprintf_s(name, L"Local\\MinHook.FreezeLock.%08lX", GetCurrentProcessId());
    }
};

void WhileOccupied(auto&& step) {
    WinHandle ready(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    WinHandle leave(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!Check(ready.handle && leave.handle, "allocate fixture events")) return;
    const WindowsFreezeName name;
    std::atomic<bool> locked = false;
    // A separate participant uses the kernel object, without sharing
    // the library globals, as another dynamically loaded mod would do.
    std::thread other([&]() {
        WinHandle mutex(CreateMutexW(nullptr, FALSE, name.name));
        if (mutex.handle && WaitForSingleObject(mutex.handle, 3000) == WAIT_OBJECT_0) locked = true;
        SetEvent(ready.handle);
        if (locked.load()) {
            WaitForSingleObject(leave.handle, 5000);
            ReleaseMutex(mutex.handle);
        }
    });
    if (Check(WaitForSingleObject(ready.handle, 4000) == WAIT_OBJECT_0 && locked.load(),
              "the other participant owns the process-wide lock"))
        step();
    SetEvent(leave.handle);
    other.join();
}

void TestContention() {
    const Entry native;
    if (!Prepare()) return;
    if (!Status(MH_QueueEnableHook(MH_ALL_HOOKS), MH_OK, "queue both hooks")) return;

    WhileOccupied([&]() {
        Status(MH_ApplyQueued(), MH_ERROR_FREEZE_LOCK, "queue application declines when lock times out");
        Check(native.Same(), "timeout leaves both target byte sequences untouched");
        Check(callA(10) == 14 && callB(10) == 27, "timeout kept both native functions");
        Status(MH_EnableHook(MH_ALL_HOOKS), MH_ERROR_FREEZE_LOCK,
               "multi-hook enable also declines");
        Status(MH_EnableHook(reinterpret_cast<void*>(&TargetA)), MH_ERROR_FREEZE_LOCK,
               "single enable also declines");
        Check(native.Same(), "neither direct enable modified target bytes");
    });

    Status(MH_ApplyQueued(), MH_OK, "the same queue can apply after the owner releases");
    Check(callA(10) == 110 && callB(10) == 210, "both local hooks active");
    const Entry installed;

    WhileOccupied([&]() {
        Status(MH_DisableHook(reinterpret_cast<void*>(&TargetA)), MH_ERROR_FREEZE_LOCK,
               "single disable declines while occupied");
        Status(MH_RemoveHook(reinterpret_cast<void*>(&TargetA)), MH_ERROR_FREEZE_LOCK,
               "remove declines before restoring enabled bytes");
        Status(MH_Uninitialize(), MH_ERROR_FREEZE_LOCK,
               "library shutdown declines before disabling active hooks");
        Check(installed.Same(), "failed exit operations retain all existing hook bytes");
        Check(callA(10) == 110 && callB(10) == 210, "failed exit operations retain working detours");
    });
    Status(MH_Uninitialize(), MH_OK, "shutdown can complete after the owner releases");
    Check(native.Same(), "original target bytes restored");
    Check(callA(10) == 14 && callB(10) == 27, "original behavior restored");
}

void TestUnavailable() {
    const Entry native;
    if (!Prepare()) return;
    const WindowsFreezeName name;
    {
        // Named Win32 events and mutexes share the kernel object namespace.
        // Use the wrong object type only inside this disposable test process
        // to exercise CreateMutexW failing, not just a timeout.
        WinHandle incompatible(CreateEventW(nullptr, TRUE, FALSE, name.name));
        if (!Check(incompatible.handle != nullptr, "prepare a disposable unavailable lock")) return;
        Status(MH_EnableHook(MH_ALL_HOOKS), MH_ERROR_FREEZE_LOCK, "availability error leaves native code");
        Check(native.Same(), "availability error did not modify either entry");
        Check(callA(10) == 14 && callB(10) == 27, "availability error retained native output");
        Check(std::strcmp(MH_StatusToString(MH_ERROR_FREEZE_LOCK), "MH_ERROR_FREEZE_LOCK") == 0,
              "lock error has a distinct diagnostic");
    }
    Status(MH_EnableHook(MH_ALL_HOOKS), MH_OK, "restored availability allows both hooks");
    Status(MH_Uninitialize(), MH_OK, "shutdown succeeds with normal lock");
    Check(native.Same(), "all original bytes restored after availability test");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    if (std::strcmp(argv[1], "contention") == 0) TestContention();
    else if (std::strcmp(argv[1], "unavailable") == 0) TestUnavailable();
    else return 2;
    std::printf("%s: %d checks, %d failed\n", argv[1], checks, failures);
    return failures == 0 ? 0 : 1;
}
