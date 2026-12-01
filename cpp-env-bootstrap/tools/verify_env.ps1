# 环境就绪自检脚本（Windows / PowerShell）
# 用法: powershell -ExecutionPolicy Bypass -File tools\verify_env.ps1

$fail = 0
function Check($name, $cmd) {
  $result = Get-Command $cmd -ErrorAction SilentlyContinue
  if ($result) {
    Write-Host "[OK]   $name -> $($result.Source)" -ForegroundColor Green
  } else {
    Write-Host "[MISS] $name (command: $cmd)" -ForegroundColor Red
    $script:fail++
  }
}

Write-Host "=== C++ 开发环境自检 ===" -ForegroundColor Cyan
Check "CMake"       "cmake"
Check "Git"         "git"
Check "Ninja"       "ninja"
Check "Conan"       "conan"
Check "cl.exe"      "cl"
Check "clang-cl"    "clang-cl"
Check "g++"         "g++"
Check "python"      "python"

Write-Host ""
Write-Host "=== 版本信息 ===" -ForegroundColor Cyan
cmake --version 2>$null | Select-Object -First 1
git --version 2>$null
conan --version 2>$null

Write-Host ""
if ($fail -gt 0) {
  Write-Host "$fail 项缺失，请按 README 的安装步骤补齐" -ForegroundColor Yellow
} else {
  Write-Host "全部工具就位！" -ForegroundColor Green
}
