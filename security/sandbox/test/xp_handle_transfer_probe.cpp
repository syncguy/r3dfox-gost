// Hosted platform experiment: explicit handle transfer vs inheritance.
// This is not the Gecko broker and the named mapping is a test-only rendezvous.
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

#include "base/win/startup_information.h"

namespace {
class Handle {
 public:
  explicit Handle(HANDLE h = nullptr) : h_(h) {}
  ~Handle() { if (h_ && h_ != INVALID_HANDLE_VALUE) ::CloseHandle(h_); }
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  HANDLE get() const { return h_; }
  explicit operator bool() const { return h_ && h_ != INVALID_HANDLE_VALUE; }
 private:
  HANDLE h_;
};

struct Transfer {
  ULONG_PTR intended;
  ULONG_PTR sentinel;
};

enum class Mode { NativeAllowlist, LegacyNone, LegacyDuplicate };

int Child(const wchar_t* name) {
  Handle mapping(::OpenFileMappingW(FILE_MAP_READ, FALSE, name));
  if (!mapping)
    return 10;
  const auto* view = static_cast<const Transfer*>(
      ::MapViewOfFile(mapping.get(), FILE_MAP_READ, 0, 0, sizeof(Transfer)));
  if (!view)
    return 11;
  Transfer values = *view;
  ::UnmapViewOfFile(view);
  // The parent checks its own event objects, not just handle-number validity.
  ::SetEvent(reinterpret_cast<HANDLE>(values.intended));
  ::SetEvent(reinterpret_cast<HANDLE>(values.sentinel));
  return 0;
}

bool RunCase(Mode mode, unsigned index) {
  SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
  Handle intended(::CreateEventW(&sa, TRUE, FALSE, nullptr));
  Handle sentinel(::CreateEventW(&sa, TRUE, FALSE, nullptr));
  if (!intended || !sentinel)
    return false;

  const std::wstring name = L"Local\\r3dfox-sandbox-probe-" +
      std::to_wstring(::GetCurrentProcessId()) + L"-" +
      std::to_wstring(::GetTickCount()) + L"-" + std::to_wstring(index);
  Handle mapping(::CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr,
      PAGE_READWRITE, 0, sizeof(Transfer), name.c_str()));
  const DWORD mapping_error = ::GetLastError();
  if (!mapping || mapping_error == ERROR_ALREADY_EXISTS)
    return false;
  auto* view = static_cast<Transfer*>(
      ::MapViewOfFile(mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof(Transfer)));
  if (!view)
    return false;

  // One cleanup path for the view; process failure paths terminate the
  // suspended/started child before returning.
  bool ok = [&]() {
    view->intended = reinterpret_cast<ULONG_PTR>(intended.get());
    view->sentinel = reinterpret_cast<ULONG_PTR>(sentinel.get());

    wchar_t path[32768] = {};
    DWORD n = ::GetModuleFileNameW(nullptr, path, 32768);
    if (!n || n >= 32768)
      return false;
    std::wstring command = L"\"" + std::wstring(path, n) +
                           L"\" --child " + name;
    std::vector<wchar_t> cmd(command.begin(), command.end());
    cmd.push_back(L'\0');

    STARTUPINFOW legacy = {};
    legacy.cb = sizeof(legacy);
    base::win::StartupInformation native;
    LPSTARTUPINFOW startup = &legacy;
    BOOL inherit = FALSE;
    DWORD flags = CREATE_SUSPENDED;
    HANDLE allow = intended.get();
    if (mode == Mode::NativeAllowlist) {
      if (!native.InitializeProcThreadAttributeList(1) ||
          !native.UpdateProcThreadAttribute(PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                            &allow, sizeof(allow)))
        return false;
      startup = native.startup_info();
      inherit = TRUE;
      flags |= EXTENDED_STARTUPINFO_PRESENT;
    }

    PROCESS_INFORMATION pi = {};
    if (!::CreateProcessW(path, cmd.data(), nullptr, nullptr, inherit,
                          flags, nullptr, nullptr, startup, &pi)) {
      std::printf("CreateProcessW failed: %lu\n", ::GetLastError());
      return false;
    }
    Handle process(pi.hProcess);
    Handle thread(pi.hThread);
    auto abort_child = [&]() {
      ::TerminateProcess(process.get(), 99);
      ::WaitForSingleObject(process.get(), 5000);
      return false;
    };

    if (mode == Mode::LegacyDuplicate) {
      HANDLE remote = nullptr;
      if (!::DuplicateHandle(::GetCurrentProcess(), intended.get(),
              process.get(), &remote, EVENT_MODIFY_STATE, FALSE, 0))
        return abort_child();
      // Publish the actual child-side handle, never the broker-side number.
      view->intended = reinterpret_cast<ULONG_PTR>(remote);
    }

    if (::ResumeThread(thread.get()) == static_cast<DWORD>(-1))
      return abort_child();
    if (::WaitForSingleObject(process.get(), 10000) != WAIT_OBJECT_0)
      return abort_child();
    DWORD exit_code = 99;
    if (!::GetExitCodeProcess(process.get(), &exit_code) || exit_code != 0)
      return false;
    const DWORD intended_state = ::WaitForSingleObject(intended.get(), 0);
    const DWORD sentinel_state = ::WaitForSingleObject(sentinel.get(), 0);
    const DWORD expected = mode == Mode::LegacyNone ? WAIT_TIMEOUT : WAIT_OBJECT_0;
    std::printf("intended=%lu expected=%lu sentinel=%lu\n",
                intended_state, expected, sentinel_state);
    return intended_state == expected && sentinel_state == WAIT_TIMEOUT;
  }();
  ::UnmapViewOfFile(view);
  return ok;
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (argc == 3 && std::wcscmp(argv[1], L"--child") == 0)
    return Child(argv[2]);
  if (argc != 1)
    return 2;
  unsigned passed = 0;
  auto check = [&passed](const char* label, bool ok) {
    std::printf("%s: %s\n", label, ok ? "PASS" : "FAIL");
    if (ok)
      ++passed;
  };
  check("native selective handle inheritance", RunCase(Mode::NativeAllowlist, 1));
  check("legacy no inheritance", RunCase(Mode::LegacyNone, 2));
  check("legacy explicit suspended-child transfer", RunCase(Mode::LegacyDuplicate, 3));
  std::printf("HANDLE_TRANSFER %u/3 PASS\n", passed);
  return passed == 3 ? 0 : 1;
}
