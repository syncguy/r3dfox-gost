// Hosted platform probe of the restricted-token launch sequence.
// No Gecko broker integration or physical XP enforcement is claimed.
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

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

bool Failure(const char* step, DWORD error) {
  std::printf("%s: FAIL winerror=%lu\n", step, error);
  return false;
}

bool PrivilegesRestricted(HANDLE token) {
  LUID traverse = {};
  if (!::LookupPrivilegeValueW(nullptr, L"SeChangeNotifyPrivilege", &traverse))
    return Failure("LookupPrivilegeValueW", ::GetLastError());
  DWORD bytes = 0;
  if (::GetTokenInformation(token, TokenPrivileges, nullptr, 0, &bytes) ||
      ::GetLastError() != ERROR_INSUFFICIENT_BUFFER || !bytes)
    return Failure("TokenPrivileges size", ::GetLastError());
  std::vector<BYTE> storage(bytes);
  if (!::GetTokenInformation(token, TokenPrivileges, storage.data(),
                             bytes, &bytes))
    return Failure("TokenPrivileges", ::GetLastError());
  const auto* privileges =
      reinterpret_cast<const TOKEN_PRIVILEGES*>(storage.data());
  for (DWORD i = 0; i < privileges->PrivilegeCount; ++i) {
    const auto& p = privileges->Privileges[i];
    if ((p.Attributes & SE_PRIVILEGE_ENABLED) &&
        (p.Luid.LowPart != traverse.LowPart ||
         p.Luid.HighPart != traverse.HighPart))
      return Failure("unexpected enabled privilege", ERROR_INVALID_DATA);
  }
  return true;
}

bool TokenHasType(HANDLE token, TOKEN_TYPE expected) {
  TOKEN_TYPE type = TokenPrimary;
  DWORD bytes = 0;
  return ::GetTokenInformation(token, TokenType, &type, sizeof(type), &bytes)
      && type == expected;
}

int Child() {
  HANDLE raw = nullptr;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &raw))
    return 10;
  Handle primary(raw);
  if (!TokenHasType(primary.get(), TokenPrimary) ||
      !PrivilegesRestricted(primary.get()))
    return 11;
  if (!::OpenThreadToken(::GetCurrentThread(), TOKEN_QUERY, TRUE, &raw))
    return 12;
  Handle initial(raw);
  if (!TokenHasType(initial.get(), TokenImpersonation) ||
      !PrivilegesRestricted(initial.get()))
    return 13;
  if (!::RevertToSelf())
    return 14;
  raw = nullptr;
  if (::OpenThreadToken(::GetCurrentThread(), TOKEN_QUERY, TRUE, &raw)) {
    ::CloseHandle(raw);
    return 15;
  }
  if (::GetLastError() != ERROR_NO_TOKEN)
    return 16;
  // Verify the effective context after reverting is the same restricted
  // primary token. Do not infer full security from the absence of a thread token.
  if (!PrivilegesRestricted(primary.get()))
    return 17;
  return 0;
}

bool Run() {
  HANDLE raw = nullptr;
  if (!::OpenProcessToken(::GetCurrentProcess(),
      TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_IMPERSONATE |
          TOKEN_ASSIGN_PRIMARY, &raw))
    return Failure("OpenProcessToken", ::GetLastError());
  Handle original(raw);
  // DISABLE_MAX_PRIVILEGE is the existing XP-native mechanism.
  // This probe does not claim the full Gecko restricting-SID/DACL policy.
  if (!::CreateRestrictedToken(original.get(), DISABLE_MAX_PRIVILEGE,
                               0, nullptr, 0, nullptr, 0, nullptr, &raw))
    return Failure("CreateRestrictedToken", ::GetLastError());
  Handle primary(raw);
  if (!TokenHasType(primary.get(), TokenPrimary) ||
      !PrivilegesRestricted(primary.get()))
    return Failure("restricted primary validation", ERROR_INVALID_DATA);
  std::puts("restricted primary token: PASS");

  // Keep the same restricted policy for this test's initial impersonation
  // token. Gecko's distinct startup/lockdown privilege policy is not tested.
  if (!::DuplicateTokenEx(primary.get(), TOKEN_QUERY | TOKEN_IMPERSONATE,
                         nullptr, SecurityImpersonation,
                         TokenImpersonation, &raw))
    return Failure("DuplicateTokenEx", ::GetLastError());
  Handle initial(raw);
  if (!TokenHasType(initial.get(), TokenImpersonation) ||
      !PrivilegesRestricted(initial.get()))
    return Failure("initial token validation", ERROR_INVALID_DATA);

  Handle job(::CreateJobObjectW(nullptr, nullptr));
  if (!job)
    return Failure("CreateJobObjectW", ::GetLastError());
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {};
  limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_ACTIVE_PROCESS |
                                           JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  limit.BasicLimitInformation.ActiveProcessLimit = 1;
  if (!::SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation,
                                 &limit, sizeof(limit)))
    return Failure("SetInformationJobObject", ::GetLastError());

  wchar_t path[32768] = {};
  DWORD n = ::GetModuleFileNameW(nullptr, path, 32768);
  if (!n || n >= 32768)
    return Failure("GetModuleFileNameW", ::GetLastError());
  std::wstring command = L"\"" + std::wstring(path, n) + L"\" --child";
  std::vector<wchar_t> cmd(command.begin(), command.end());
  cmd.push_back(L'\0');
  STARTUPINFOW startup = {};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION pi = {};
  if (!::CreateProcessAsUserW(primary.get(), path, cmd.data(), nullptr,
                             nullptr, FALSE, CREATE_SUSPENDED,
                             nullptr, nullptr, &startup, &pi))
    return Failure("CreateProcessAsUserW", ::GetLastError());
  Handle process(pi.hProcess);
  Handle thread(pi.hThread);
  auto abort_child = [&](const char* step, DWORD error) {
    ::TerminateProcess(process.get(), 99);
    ::WaitForSingleObject(process.get(), 5000);
    return Failure(step, error);
  };
  std::puts("CreateProcessAsUserW suspended legacy launch: PASS");

  if (!::AssignProcessToJobObject(job.get(), process.get()))
    return abort_child("AssignProcessToJobObject", ::GetLastError());
  BOOL member = FALSE;
  if (!::IsProcessInJob(process.get(), job.get(), &member) || !member)
    return abort_child("IsProcessInJob", ERROR_INVALID_DATA);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION actual = {};
  if (!::QueryInformationJobObject(job.get(), JobObjectExtendedLimitInformation,
                                   &actual, sizeof(actual), nullptr) ||
      !(actual.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_ACTIVE_PROCESS) ||
      actual.BasicLimitInformation.ActiveProcessLimit != 1)
    return abort_child("job limit readback", ERROR_INVALID_DATA);
  std::puts("suspended child job membership and limit readback: PASS");

  HANDLE target_thread = thread.get();
  if (!::SetThreadToken(&target_thread, initial.get()))
    return abort_child("SetThreadToken", ::GetLastError());
  std::puts("initial impersonation token attached: PASS");
  if (::ResumeThread(thread.get()) != 1)
    return abort_child("ResumeThread", ::GetLastError());
  if (::WaitForSingleObject(process.get(), 15000) != WAIT_OBJECT_0)
    return abort_child("child wait", ERROR_TIMEOUT);
  DWORD exit_code = 99;
  if (!::GetExitCodeProcess(process.get(), &exit_code))
    return Failure("GetExitCodeProcess", ::GetLastError());
  if (exit_code != 0) {
    std::printf("child token/revert check failed: exit=%lu\n", exit_code);
    return false;
  }
  std::puts("child primary/impersonation validation and RevertToSelf: PASS");
  return true;
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (argc == 2 && std::wcscmp(argv[1], L"--child") == 0)
    return Child();
  if (argc != 1)
    return 2;
  if (!Run())
    return 1;
  std::puts("RESTRICTED_LAUNCH 5/5 PASS");
  return 0;
}
