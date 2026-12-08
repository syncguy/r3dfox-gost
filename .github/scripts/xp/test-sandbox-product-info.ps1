# Dedicated hosted product-info compatibility test, not production build.
$ErrorActionPreference = 'Stop'
$actual = (git rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $actual -cne $env:SOURCE_SHA) {
  throw 'Source identity mismatch'
}
$out = Join-Path $env:GITHUB_WORKSPACE 'xp-sandbox-product-info-evidence'
New-Item -ItemType Directory -Force $out | Out-Null
"source=$actual" | Set-Content "$out/identity.txt"
"controller=$env:GITHUB_SHA" | Add-Content "$out/identity.txt"
"hosted Windows Server 2022, MSVC x86, modern CRT; not physical XP" | Add-Content "$out/identity.txt"
$chromium = Join-Path $env:GITHUB_WORKSPACE 'security/sandbox/chromium'
$probe = Join-Path $env:GITHUB_WORKSPACE 'security/sandbox/test/xp_product_info_probe.cpp'
$owner = Get-Content -Raw (Join-Path $chromium 'base/win/windows_version.cc')
if ($owner -notmatch 'internal::QueryProductInfoForVersion\(\s*version_info\.dwMajorVersion,\s*version_info\.dwMinorVersion\)' -or
    $owner -match '::GetProductInfo\s*\(') {
  throw 'OSInfo owner does not use the expected shared helper'
}
Push-Location $out
try {
  & cl.exe /nologo /std:c++17 /EHsc /MT /W4 "/I$chromium" $probe /Fe:product-info-probe.exe 2>&1 | Tee-Object -FilePath probe-build.txt
  if ($LASTEXITCODE -ne 0) { throw 'Probe compile/link failed' }
  & dumpbin.exe /headers product-info-probe.exe 2>&1 | Set-Content probe-headers.txt
  if ($LASTEXITCODE -ne 0) { throw 'PE header inspection failed' }
  if (-not (Select-String -Path probe-headers.txt -Pattern '14C machine \(x86\)' -Quiet)) {
    throw 'Expected x86 probe'
  }
  & dumpbin.exe /imports product-info-probe.exe 2>&1 | Set-Content probe-imports.txt
  if ($LASTEXITCODE -ne 0) { throw 'Import inspection failed' }
  if (Select-String -Path probe-imports.txt -Pattern '\bGetProductInfo\b' -Quiet) {
    throw 'Unexpected hard GetProductInfo import'
  }
  & .\product-info-probe.exe 2>&1 | Tee-Object -FilePath probe-runtime.txt
  if ($LASTEXITCODE -ne 0) { throw 'Hosted product-info probe failed' }
  if (-not (Select-String -Path probe-runtime.txt -SimpleMatch 'PRODUCT_INFO 8/8 PASS' -Quiet)) {
    throw 'Incomplete test result'
  }
} finally {
  Pop-Location
}
