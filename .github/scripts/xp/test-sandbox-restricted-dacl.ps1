# Hosted access-control probe; no production browser build.
$ErrorActionPreference = 'Stop'
$actual = (git rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $actual -cne $env:SOURCE_SHA) {
  throw 'Source identity mismatch'
}
$out = Join-Path $env:GITHUB_WORKSPACE 'xp-sandbox-restricted-dacl-evidence'
New-Item -ItemType Directory -Force $out | Out-Null
"source=$actual" | Set-Content "$out/identity.txt"
"controller=$env:GITHUB_SHA" | Add-Content "$out/identity.txt"
"hosted Windows Server 2022; MSVC x86 modern CRT; test-owned descriptors only" | Add-Content "$out/identity.txt"
$probe = Join-Path $env:GITHUB_WORKSPACE 'security/sandbox/test/xp_restricted_dacl_probe.cpp'
Push-Location $out
try {
  & cl.exe /nologo /std:c++17 /EHsc /MT /W4 $probe /Fe:restricted-dacl-probe.exe /link advapi32.lib 2>&1 | Tee-Object -FilePath probe-build.txt
  if ($LASTEXITCODE -ne 0) { throw 'Probe compile/link failed' }
  & dumpbin.exe /headers restricted-dacl-probe.exe 2>&1 | Set-Content probe-headers.txt
  if ($LASTEXITCODE -ne 0) { throw 'PE header inspection failed' }
  if (-not (Select-String -Path probe-headers.txt -Pattern '14C machine \(x86\)' -Quiet)) {
    throw 'Expected x86 probe'
  }
  & dumpbin.exe /imports restricted-dacl-probe.exe 2>&1 | Set-Content probe-imports.txt
  if ($LASTEXITCODE -ne 0) { throw 'PE import inspection failed' }
  foreach ($api in @('CreateRestrictedToken','IsTokenRestricted','AccessCheck','InitializeAcl','AddAccessAllowedAce','SetSecurityDescriptorDacl')) {
    if (-not (Select-String -Path probe-imports.txt -Pattern "\b$api\b" -Quiet)) {
      throw "Expected real native import missing: $api"
    }
  }
  & .\restricted-dacl-probe.exe 2>&1 | Tee-Object -FilePath probe-runtime.txt
  if ($LASTEXITCODE -ne 0) { throw 'Hosted restricted-DACL probe failed' }
  if (-not (Select-String -Path probe-runtime.txt -SimpleMatch 'RESTRICTED_DACL 4/4 PASS' -Quiet)) {
    throw 'Incomplete test result'
  }
} finally {
  Pop-Location
}
