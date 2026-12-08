# Dedicated hosted sandbox probe; not used by production XP workflows.
$ErrorActionPreference = 'Stop'
$actual = (git rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $actual -cne $env:SOURCE_SHA) {
  throw 'Source identity mismatch'
}
$out = Join-Path $env:GITHUB_WORKSPACE 'xp-sandbox-probe-evidence'
New-Item -ItemType Directory -Force $out | Out-Null
"source=$actual" | Set-Content "$out/identity.txt"
"controller=$env:GITHUB_SHA" | Add-Content "$out/identity.txt"
"runner=Windows Server 2022; hosted MSVC x86; not physical XP" | Add-Content "$out/identity.txt"
$chromium = Join-Path $env:GITHUB_WORKSPACE 'security/sandbox/chromium'
$owner = Join-Path $chromium 'base/win/startup_information.cc'
$probe = Join-Path $env:GITHUB_WORKSPACE 'security/sandbox/test/xp_startup_information_probe.cpp'
Push-Location $out
try {
  & cl.exe /nologo /std:c++17 /EHsc /MT /W4 /c "/I$chromium" $owner /Fo:owner.obj 2>&1 | Tee-Object -FilePath owner-build.txt
  if ($LASTEXITCODE -ne 0) { throw 'Actual owner compile failed' }
  & dumpbin.exe /symbols owner.obj 2>&1 | Set-Content owner-symbols.txt
  if ($LASTEXITCODE -ne 0) { throw 'Owner symbol audit failed' }
  $api = 'InitializeProcThreadAttributeList|UpdateProcThreadAttribute|DeleteProcThreadAttributeList'
  if (Select-String -Path owner-symbols.txt -Pattern "UNDEF.*($api)" -Quiet) {
    throw 'Unexpected unresolved extended attribute API in owner'
  }
  & cl.exe /nologo /std:c++17 /EHsc /MT /W4 "/I$chromium" $probe /Fe:startup-information-probe.exe 2>&1 | Tee-Object -FilePath probe-build.txt
  if ($LASTEXITCODE -ne 0) { throw 'Probe compile/link failed' }
  & dumpbin.exe /headers startup-information-probe.exe 2>&1 | Set-Content probe-headers.txt
  if ($LASTEXITCODE -ne 0) { throw 'PE header inspection failed' }
  if (-not (Select-String -Path probe-headers.txt -Pattern '14C machine \(x86\)' -Quiet)) {
    throw 'Expected x86 probe'
  }
  & dumpbin.exe /imports startup-information-probe.exe 2>&1 | Set-Content probe-imports.txt
  if ($LASTEXITCODE -ne 0) { throw 'PE import inspection failed' }
  if (Select-String -Path probe-imports.txt -Pattern $api -Quiet) {
    throw 'Unexpected extended attribute API in probe import table'
  }
  & .\startup-information-probe.exe 2>&1 | Tee-Object -FilePath probe-runtime.txt
  if ($LASTEXITCODE -ne 0) { throw 'Hosted probe failed' }
  if (-not (Select-String -Path probe-runtime.txt -SimpleMatch 'STARTUP_INFORMATION 6/6 PASS' -Quiet)) {
    throw 'Incomplete probe result'
  }
} finally {
  Pop-Location
}
