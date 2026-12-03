# check-layers.ps1 —— 分层守卫 + 第三方隔离检查（appfw）
# 规则：
#   1. foundation 不得 include <core/...>（基础设施不反向依赖宿主）。
#   2. 除 foundation 外，core/plugins/tests/include 不得出现业务第三方符号或头
#      （nlohmann / ixwebsocket / zlib / miniz / sqlite3 / mbedtls）。第三方只允许在 foundation 内部。
#      googletest 属测试工具链，不在此约束内。
# 任何违规输出明细并以退出码 1 结束；全部通过输出 OK 并退出 0。
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot   # cpp-env-bootstrap 根
$script:failures = @()

$thirdParty = 'nlohmann::|ixwebsocket::|#include\s*<\s*(nlohmann|ixwebsocket)/|#include\s*[<"](zlib|miniz|sqlite3|mbedtls)|sqlite3_|mz_zip_|MINIZ_NO_|mbedtls_'

function Add-Scan {
  param([string]$dir, [string]$pattern, [string]$message)
  if (-not (Test-Path $dir)) { return }
  Get-ChildItem -Path $dir -Recurse -Include *.cpp,*.h -File | ForEach-Object {
    $file = $_.FullName
    $n = 0
    foreach ($line in (Get-Content $file)) {
      $n++
      if ($line.TrimStart().StartsWith('//')) { continue }  # 跳过整行注释，降低误报
      if ($line -cmatch $pattern) { $script:failures += "${message}: ${file}:${n}" }
    }
  }
}

# 规则 1：foundation 不反向依赖 core
Add-Scan (Join-Path $root 'foundation') '#include\s*<core/' 'foundation must not include core'

# 规则 2：第三方仅 foundation
foreach ($d in 'core','plugins','tests','include') {
  Add-Scan (Join-Path $root $d) $thirdParty 'third-party reference outside foundation'
}

if ($script:failures.Count -gt 0) {
  Write-Host 'check-layers FAILED:' -ForegroundColor Red
  $script:failures | ForEach-Object { Write-Host ('  ' + $_) }
  exit 1
}
Write-Host 'check-layers OK: layering + third-party isolation verified' -ForegroundColor Green
exit 0
