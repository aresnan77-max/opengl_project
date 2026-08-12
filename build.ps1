# 本地构建辅助脚本（CLion 自带工具链，PATH 未全局注册时使用）
#   用法： .\build.ps1                       # 配置 + 构建全部
#          .\build.ps1 lesson_20_20_framebuffers ...
param([Parameter(ValueFromRemainingArguments = $true)][string[]]$Targets)

$clion  = "D:\CLion 2025.3.1"
$env:PATH = "$clion\bin\mingw\bin;$clion\bin\cmake\win\x64\bin;$clion\bin\ninja\win\x64;" + $env:PATH

cmake -S . -B cmake-build-debug
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($Targets) {
    cmake --build cmake-build-debug --target $Targets -j 6
} else {
    cmake --build cmake-build-debug -j 6
}
exit $LASTEXITCODE
