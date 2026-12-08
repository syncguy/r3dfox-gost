// Hosted access-control verification using only test-owned security descriptors.
// No system ACL changes, Gecko integration, or physical XP claim.
#include <windows.h>
#include <cstdio>
#include <vector>

namespace {
class Handle {
 public:
  explicit Handle(HANDLE h = nullptr) : h_(h) {}
  ~Handle() { if (h_) ::CloseHandle(h_); }
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  HANDLE get() const { return h_; }
 private:
  HANDLE h_;
};

constexpr DWORD kTestAccess = 1;

bool Fail(const char* step, DWORD error) {
  std::printf("%s: FAIL winerror=%lu\n", step, error);
  return false;
}

bool CheckAccess(HANDLE token, PSID user, PSID group, PSID restricted,
                 bool grant_user, bool grant_restricted, bool expected) {
  const DWORD size = sizeof(ACL) +
      (grant_user ? sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD) +
                        ::GetLengthSid(user) : 0) +
      (grant_restricted ? sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD) +
                              ::GetLengthSid(restricted) : 0);
  std::vector<BYTE> storage(size);
  PACL acl = reinterpret_cast<PACL>(storage.data());
  if (!::InitializeAcl(acl, size, ACL_REVISION))
    return Fail("InitializeAcl", ::GetLastError());
  if (grant_user &&
      !::AddAccessAllowedAce(acl, ACL_REVISION, kTestAccess, user))
    return Fail("AddAccessAllowedAce(user)", ::GetLastError());
  if (grant_restricted &&
      !::AddAccessAllowedAce(acl, ACL_REVISION, kTestAccess, restricted))
    return Fail("AddAccessAllowedAce(restricted)", ::GetLastError());

  SECURITY_DESCRIPTOR sd = {};
  if (!::InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION) ||
      !::SetSecurityDescriptorOwner(&sd, user, FALSE) ||
      !::SetSecurityDescriptorGroup(&sd, group, FALSE) ||
      !::SetSecurityDescriptorDacl(&sd, TRUE, acl, FALSE) ||
      !::IsValidSecurityDescriptor(&sd))
    return Fail("security descriptor", ::GetLastError());

  GENERIC_MAPPING mapping = {kTestAccess, kTestAccess, kTestAccess, kTestAccess};
  // AccessCheck requires an impersonation token and a privilege-set buffer.
  std::vector<BYTE> privileges(1024);
  DWORD bytes = static_cast<DWORD>(privileges.size());
  DWORD granted = 0;
  BOOL allowed = FALSE;
  if (!::AccessCheck(&sd, token, kTestAccess, &mapping,
                     reinterpret_cast<PPRIVILEGE_SET>(privileges.data()),
                     &bytes, &granted, &allowed))
    return Fail("AccessCheck", ::GetLastError());
  if (!!allowed != expected ||
      (expected && (granted & kTestAccess) != kTestAccess) ||
      (!expected && (granted & kTestAccess)))
    return Fail("access decision mismatch", ERROR_INVALID_DATA);
  return true;
}

bool Run() {
  HANDLE raw = nullptr;
  if (!::OpenProcessToken(::GetCurrentProcess(),
      TOKEN_QUERY | TOKEN_DUPLICATE, &raw))
    return Fail("OpenProcessToken", ::GetLastError());
  Handle original(raw);
  DWORD bytes = 0;
  if (::GetTokenInformation(original.get(), TokenUser, nullptr, 0, &bytes) ||
      ::GetLastError() != ERROR_INSUFFICIENT_BUFFER || !bytes)
    return Fail("TokenUser size", ::GetLastError());
  std::vector<BYTE> user_storage(bytes);
  if (!::GetTokenInformation(original.get(), TokenUser, user_storage.data(),
                             bytes, &bytes))
    return Fail("TokenUser", ::GetLastError());
  PSID user = reinterpret_cast<TOKEN_USER*>(user_storage.data())->User.Sid;

  bytes = 0;
  if (::GetTokenInformation(original.get(), TokenPrimaryGroup, nullptr, 0, &bytes) ||
      ::GetLastError() != ERROR_INSUFFICIENT_BUFFER || !bytes)
    return Fail("TokenPrimaryGroup size", ::GetLastError());
  std::vector<BYTE> group_storage(bytes);
  if (!::GetTokenInformation(original.get(), TokenPrimaryGroup,
                             group_storage.data(), bytes, &bytes))
    return Fail("TokenPrimaryGroup", ::GetLastError());
  PSID group = reinterpret_cast<TOKEN_PRIMARY_GROUP*>(group_storage.data())->PrimaryGroup;

  BYTE sid_storage[SECURITY_MAX_SID_SIZE] = {};
  DWORD sid_size = sizeof(sid_storage);
  if (!::CreateWellKnownSid(WinRestrictedCodeSid, nullptr, sid_storage, &sid_size))
    return Fail("CreateWellKnownSid", ::GetLastError());
  PSID restricted = sid_storage;
  SID_AND_ATTRIBUTES restriction = {restricted, 0};
  if (!::CreateRestrictedToken(original.get(), DISABLE_MAX_PRIVILEGE,
                                0, nullptr, 0, nullptr, 1, &restriction, &raw))
    return Fail("CreateRestrictedToken", ::GetLastError());
  Handle limited(raw);
  if (!::IsTokenRestricted(limited.get()))
    return Fail("restricting SID absent", ERROR_INVALID_DATA);

  if (!::DuplicateTokenEx(original.get(), TOKEN_QUERY, nullptr,
      SecurityImpersonation, TokenImpersonation, &raw))
    return Fail("DuplicateTokenEx baseline", ::GetLastError());
  Handle normal(raw);
  if (!::DuplicateTokenEx(limited.get(), TOKEN_QUERY, nullptr,
      SecurityImpersonation, TokenImpersonation, &raw))
    return Fail("DuplicateTokenEx restricted", ::GetLastError());
  Handle restricted_imp(raw);

  unsigned passed = 0;
  auto check = [&](const char* label, HANDLE token, bool u, bool r, bool expected) {
    bool ok = CheckAccess(token, user, group, restricted, u, r, expected);
    std::printf("%s: %s\n", label, ok ? "PASS" : "FAIL");
    if (ok) ++passed;
  };
  check("baseline user-only DACL allows", normal.get(), true, false, true);
  check("restricted token user-only DACL denies", restricted_imp.get(), true, false, false);
  check("restricted token both SID grants allow", restricted_imp.get(), true, true, true);
  check("restricted token empty DACL denies", restricted_imp.get(), false, false, false);
  std::printf("RESTRICTED_DACL %u/4 PASS\n", passed);
  return passed == 4;
}
}  // namespace

int main() {
  return Run() ? 0 : 1;
}
