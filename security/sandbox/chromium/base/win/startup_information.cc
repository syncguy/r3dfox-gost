// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/win/startup_information.h"

#include <utility>

namespace {

// Adapt the upstream legacy STARTUPINFO path without making any of the
// extended attribute APIs hard imports. Resolve the complete API family:
// an incomplete family must not be used to create a less restricted child.
struct AttributeApis {
  decltype(&::InitializeProcThreadAttributeList) initialize = nullptr;
  decltype(&::UpdateProcThreadAttribute) update = nullptr;
  decltype(&::DeleteProcThreadAttributeList) destroy = nullptr;

  explicit operator bool() const { return initialize && update && destroy; }
};

AttributeApis ResolveAttributeApis() {
  HMODULE kernel32 = ::GetModuleHandleW(L"kernel32.dll");
  if (!kernel32)
    return {};
  return {
      reinterpret_cast<decltype(AttributeApis::initialize)>(
          ::GetProcAddress(kernel32, "InitializeProcThreadAttributeList")),
      reinterpret_cast<decltype(AttributeApis::update)>(
          ::GetProcAddress(kernel32, "UpdateProcThreadAttribute")),
      reinterpret_cast<decltype(AttributeApis::destroy)>(
          ::GetProcAddress(kernel32, "DeleteProcThreadAttributeList")),
  };
}

}  // namespace

namespace base {
namespace win {

StartupInformation::StartupInformation() : startup_info_() {
  startup_info_.StartupInfo.cb =
      ResolveAttributeApis() ? sizeof(startup_info_) : sizeof(STARTUPINFOW);
}

StartupInformation::~StartupInformation() {
  if (startup_info_.lpAttributeList) {
    // kernel32 is process-lifetime; an initialized list implies all three
    // functions were available.
    ResolveAttributeApis().destroy(startup_info_.lpAttributeList);
  }
}

bool StartupInformation::InitializeProcThreadAttributeList(
    DWORD attribute_count) {
  if (startup_info_.StartupInfo.cb != sizeof(startup_info_) ||
      startup_info_.lpAttributeList) {
    return false;
  }

  const auto apis = ResolveAttributeApis();
  if (!apis)
    return false;

  SIZE_T size = 0;
  apis.initialize(nullptr, attribute_count, 0, &size);
  if (size == 0)
    return false;

  auto attribute_list = std::make_unique<char[]>(size);
  auto* attribute_list_ptr =
      reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attribute_list.get());
  if (!apis.initialize(attribute_list_ptr, attribute_count, 0, &size)) {
    return false;
  }

  attribute_list_ = std::move(attribute_list);
  startup_info_.lpAttributeList = attribute_list_ptr;

  return true;
}

bool StartupInformation::UpdateProcThreadAttribute(DWORD_PTR attribute,
                                                   void* value,
                                                   size_t size) {
  if (!startup_info_.lpAttributeList)
    return false;
  const auto apis = ResolveAttributeApis();
  return apis && !!apis.update(startup_info_.lpAttributeList, 0, attribute,
                               value, size, nullptr, nullptr);
}

}  // namespace win
}  // namespace base
