// Hosted test of the exact product-info helper used by OSInfo.
#include "base/win/product_info_compat.h"

#include <cstdio>
#include <cstring>
#include <cwchar>

using base::win::internal::QueryProductInfoForVersion;

namespace {
enum class Mode { Success, NoModule, NoExport, FailedCall };
Mode gMode = Mode::Success;
unsigned gModuleCalls = 0, gExportCalls = 0, gQueryCalls = 0;
DWORD gMajor = 0, gMinor = 0;
bool gArgsValid = true;

BOOL WINAPI FakeProductInfo(DWORD major, DWORD minor, DWORD sp_major,
                            DWORD sp_minor, PDWORD product) {
  ++gQueryCalls;
  gMajor = major;
  gMinor = minor;
  if (sp_major || sp_minor || !product) {
    gArgsValid = false;
    return FALSE;
  }
  // Deliberately dirty the output even on failure.
  *product = gMode == Mode::FailedCall ? 0xDEADBEEF : PRODUCT_PROFESSIONAL;
  return gMode != Mode::FailedCall;
}

HMODULE WINAPI FakeModule(LPCWSTR name) {
  ++gModuleCalls;
  if (!name || std::wcscmp(name, L"kernel32.dll") != 0)
    gArgsValid = false;
  return gMode == Mode::NoModule ? nullptr
                                : reinterpret_cast<HMODULE>(1);
}

FARPROC WINAPI FakeExport(HMODULE module, LPCSTR name) {
  ++gExportCalls;
  if (module != reinterpret_cast<HMODULE>(1) ||
      !name || std::strcmp(name, "GetProductInfo") != 0)
    gArgsValid = false;
  return gMode == Mode::NoExport
             ? nullptr
             : reinterpret_cast<FARPROC>(&FakeProductInfo);
}

bool Case(DWORD major, DWORD minor, Mode mode, DWORD expected,
          unsigned modules, unsigned exports, unsigned queries) {
  gMode = mode;
  gModuleCalls = gExportCalls = gQueryCalls = 0;
  gMajor = gMinor = 0;
  gArgsValid = true;
  DWORD actual = QueryProductInfoForVersion(major, minor, FakeModule, FakeExport);
  return actual == expected && gArgsValid && gModuleCalls == modules &&
         gExportCalls == exports && gQueryCalls == queries &&
         (!queries || (gMajor == major && gMinor == minor));
}

bool NativeCase() {
  HMODULE kernel32 = ::GetModuleHandleW(L"kernel32.dll");
  if (!kernel32)
    return false;
  auto query = reinterpret_cast<decltype(&::GetProductInfo)>(
      ::GetProcAddress(kernel32, "GetProductInfo"));
  DWORD expected = 0;
  return query && query(10, 0, 0, 0, &expected) && expected != 0 &&
         QueryProductInfoForVersion(10, 0) == expected;
}
}  // namespace

int main() {
  unsigned passed = 0;
  auto check = [&passed](const char* label, bool ok) {
    std::printf("%s: %s\n", label, ok ? "PASS" : "FAIL");
    if (ok)
      ++passed;
  };
  check("XP 5.1 no lookup", Case(5, 1, Mode::Success, 0, 0, 0, 0));
  check("Server 2003 5.2 no lookup", Case(5, 2, Mode::Success, 0, 0, 0, 0));
  check("Vista missing kernel32", Case(6, 0, Mode::NoModule, 0, 1, 0, 0));
  check("Vista missing export", Case(6, 0, Mode::NoExport, 0, 1, 1, 0));
  check("failed call discards dirty output", Case(6, 1, Mode::FailedCall, 0, 1, 1, 1));
  check("Vista successful query", Case(6, 0, Mode::Success, PRODUCT_PROFESSIONAL, 1, 1, 1));
  check("Win10 successful query", Case(10, 0, Mode::Success, PRODUCT_PROFESSIONAL, 1, 1, 1));
  check("native resolver query", NativeCase());
  std::printf("PRODUCT_INFO %u/8 PASS\n", passed);
  return passed == 8 ? 0 : 1;
}
