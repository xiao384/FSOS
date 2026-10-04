# verify-py64.ps1 - 64 位内核 MicroPython REPL 验证 (薄转发壳)
#
# 原实现: 84 行 PowerShell, QEMU 无头 + monitor sendkey 注入 + 串口捕获。
# 现实现: 转发到 fsos.py verify --smoke, 由 verify_boot.py 提供等价冒烟验证。
#
# 用法: .\verify-py64.ps1
$ErrorActionPreference = 'Stop'
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$FsosPy = Join-Path $ScriptDir "tools\fsos.py"

# 定位 Python: 优先 PATH, 再试 py 启动器, 最后搜用户级/全局安装目录 (不绑定用户名)
$py = Get-Command python -ErrorAction SilentlyContinue
if (-not $py) {
    $py = Get-Command py -ErrorAction SilentlyContinue
}
if (-not $py) {
    $pyCands = @()
    $pyRoots = @(
        "$env:LOCALAPPDATA\Programs\Python",
        "$env:ProgramFiles\Python",
        "${env:ProgramFiles(x86)}\Python"
    )
    foreach ($v in @("Python314", "Python313", "Python312", "Python311", "Python310", "Python39")) {
        foreach ($root in $pyRoots) {
            if (-not $root) { continue }
            $c = Join-Path $root "$v\python.exe"
            if (Test-Path $c) { $pyCands += $c }
        }
    }
    foreach ($c in $pyCands) {
        if (Test-Path $c) { $py = [PSCustomObject]@{ Source = $c }; break }
    }
}
if (-not $py) {
    Write-Host "[!] Python not found. Install Python 3.12+ or add to PATH." -ForegroundColor Red
    exit 4
}

Write-Host "[verify-py64] Forwarding to fsos.py verify --smoke ..." -ForegroundColor Cyan
& $py.Source $FsosPy verify --smoke --timeout 30 --no-gdb
exit $LASTEXITCODE
