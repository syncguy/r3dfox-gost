// Focused Windows XP sandbox compatibility probe. Hosted execution only;
// this does not prove XP loader compatibility or sandbox enforcement.
#include <windows.h>

#include <cstdio>
#include <cstring>

namespace {
const char* gMissingExport = nullptr;
bool gHideAll = false;

// Inject missing exports only into the real StartupInformation owner below.
// The native case forwards directly to the system GetProcAddress.
FARPROC WINAPI ProbeGetProcAddress(HMODULE module, LPCSTR name) {
  if (gHideAll ||
      (gMissingExport && std::strcmp(name, gMissingExport) == 0)) {
    return nullptr;
  }
  return ::GetProcAddress(module, name);
}
}  // namespace

#define GetProcAddress ProbeGetProcAddress
#include "base/win/startup_information.cc"
#undef GetProcAddress

namespace {
bool NativeCase() {
  SECURITY_ATTRIBUTES security = {sizeof(security), nullptr, TRUE};
  HANDLE event = ::CreateEventW(&security, TRUE, FALSE, nullptr);
  if (!event)
    return false;

  bool ok;
  {
    base::win::StartupInformation startup;
    ok = startup.startup_info()->cb == sizeof(STARTUPINFOEXW) &&
         !startup.has_extended_startup_info() &&
         !startup.UpdateProcThreadAttribute(PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                            &event, sizeof(event)) &&
         startup.InitializeProcThreadAttributeList(1) &&
         startup.has_extended_startup_info() &&
         !startup.InitializeProcThreadAttributeList(1) &&
         startup.UpdateProcThreadAttribute(PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                           &event, sizeof(event));
  }
  ::CloseHandle(event);
  return ok;
}

bool MissingCase() {
  base::win::StartupInformation startup;
  HANDLE event = nullptr;
  return startup.startup_info()->cb == sizeof(STARTUPINFOW) &&
         !startup.has_extended_startup_info() &&
         !startup.InitializeProcThreadAttributeList(1) &&
         !startup.UpdateProcThreadAttribute(PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                            &event, sizeof(event)) &&
         !startup.has_extended_startup_info();
}
}  // namespace

int main() {
  unsigned passed = 0;
  auto check = [&passed](const char* label, bool ok) {
    std::printf("%s: %s\n", label, ok ? "PASS" : "FAIL");
    if (ok)
      ++passed;
  };

  check("native attribute lifecycle", NativeCase());
  gHideAll = true;
  check("all extended exports absent", MissingCase());
  gHideAll = false;
  for (const char* name : {"InitializeProcThreadAttributeList",
                           "UpdateProcThreadAttribute",
                           "DeleteProcThreadAttributeList"}) {
    gMissingExport = name;
    check(name, MissingCase());
  }
  gMissingExport = nullptr;
  check("native lifecycle after missing exports", NativeCase());

  std::printf("STARTUP_INFORMATION %u/6 PASS\n", passed);
  return passed == 6 ? 0 : 1;
}
