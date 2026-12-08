# Hosted platform probe only. No browser or sandbox policy is built here.
$ErrorActionPreference = 'Stop'
$actual = (git rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $actual -cne $env:SOURCE_SHA) {
  throw 'Source identity mismatch'
}
$out = Join-Path $env:GITHUB_WORKSPACE 'xp-sandbox-handle-transfer-evidence'
New-Item -ItemType Directory -Force $out | Out-Null
"source=$actual" | Set-Content "$out/identity.txt"
"controller=$env:GITHUB_SHA" | Add-Content "$out/identity.txt"
"hosted Windows Server 2022, MSVC x86, modern CRT; test-only rendezvous; no sandbox enforcement" | Add-Content "$out/identity.txt"
$chromium = Join-Path $env:GITHUB_WORKSPACE 'security/sandbox/chromium'
$owner = Join-Path $chromium 'base/win/startup_information.cc'
$probe = Join-Path $env:GITHUB_WORKSPACE 'security/sandbox/test/xp_handle_transfer_probe.cpp'
Push-Location $out
try {
  & cl.exe /nologo /std:c++17 /EHsc /MT /W4 "/I$chromium" $probe $owner /Fe:handle-transfer-probe.exe 2>&1 | Tee-Object -FilePath probe-build.txt
  if ($LASTEXITCODE -ne 0) { throw 'Probe compile/link failed' }
  & dumpbin.exe /headers handle-transfer-probe.exe 2>&1 | Set-Content probe-headers.txt
  if ($LASTEXITCODE -ne 0) { throw 'PE header inspection failed' }
  if (-not (Select-String -Path probe-headers.txt -Pattern '14C machine \(x86\)' -Quiet)) {
    throw 'Expected x86 probe'
  }
  & dumpbin.exe /imports handle-transfer-probe.exe 2>&1 | Set-Content probe-imports.txt
  if ($LASTEXITCODE -ne 0) { throw 'PE import inspection failed' }
  if (Select-String -Path probe-imports.txt -Pattern '\b(InitializeProcThreadAttributeList|UpdateProcThreadAttribute|DeleteProcThreadAttributeList)\b' -Quiet) {
    throw 'Unexpected hard extended attribute API import'
  }
  & .\handle-transfer-probe.exe 2>&1 | Tee-Object -FilePath probe-runtime.txt
  if ($LASTEXITCODE -ne 0) { throw 'Hosted handle-transfer probe failed' }
  if (-not (Select-String -Path probe-runtime.txt -SimpleMatch 'HANDLE_TRANSFER 3/3 PASS' -Quiet)) {
    throw 'Incomplete test result'
  }
} finally {
  Pop-Location
}
