// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#ifndef BASE_WIN_PRODUCT_INFO_COMPAT_H_
#define BASE_WIN_PRODUCT_INFO_COMPAT_H_

#include <windows.h>

namespace base {
namespace win {
namespace internal {

// Keep XP product classification in OSInfo. On Vista+ query the optional
// export, and never consume an output value from a failed call.
// Resolver parameters permit deterministic testing of the actual helper.
inline DWORD QueryProductInfoForVersion(
    DWORD major, DWORD minor,
    decltype(&::GetModuleHandleW) get_module = ::GetModuleHandleW,
    decltype(&::GetProcAddress) get_proc = ::GetProcAddress) {
  if (major < 6)
    return 0;

  HMODULE kernel32 = get_module(L"kernel32.dll");
  if (!kernel32)
    return 0;

  auto get_product_info = reinterpret_cast<decltype(&::GetProductInfo)>(
      get_proc(kernel32, "GetProductInfo"));
  DWORD os_type = 0;
  if (!get_product_info ||
      !get_product_info(major, minor, 0, 0, &os_type)) {
    return 0;
  }
  return os_type;
}

}  // namespace internal
}  // namespace win
}  // namespace base

#endif  // BASE_WIN_PRODUCT_INFO_COMPAT_H_
