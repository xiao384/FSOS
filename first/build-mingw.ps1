# ============================================================
# first project - MinGW 构建脚本 (薄转发壳, 转发到 fsos.py build)
#
# 原实现: 465 行 PowerShell 构建编排 (NASM + GCC + LD + objcopy + 模块链接)。
# 现实现: 转发到 fsos.py build, 由 kernel_build.py 提供等价功能。
#
# 产出: kernel.exe (PE 参考) + kernel.bin (干净扁平内核)
#       + boot.bin (引导扇区) + image.img (可启动软/硬盘镜像)
#       + CINT.MOD / JVM.MOD (解释器模块) + FSOS.iso (El Torito)
#
# 参数映射 (与 fsos.py build 一一对应):
#   -Arch x64 (默认) : 64 位长模式内核   -> --arch x64
#   -Arch x86        : 32 位保护模式内核  -> --arch x86
#   -Clean           : 清理后全量构建     -> --clean
#   -Run             : 构建后启动 QEMU    -> --run
#   -NoPython        : 轻量桩构建 (不链接 MicroPython) -> --no-python
#                       默认(无开关)交付构建已接入 MicroPython 运行时
#
# 注意: PowerShell 5.1 的 -Clean 会触发 Remove-Item bug,
#       建议手动清理目录后用不带 -Clean 的构建。
# ============================================================
param(
    [ValidateSet("x64","x86")]
    [string]$Arch = "x64",
    [switch]$Clean,
    [switch]$Run,
    [switch]$WithPython,
    [switch]$NoPython
)

$ErrorActionPreference = "Stop"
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

# 构造 fsos.py 参数: --platform 是全局参数, 必须置于子命令 build 之前
$cmdArgs = @("--platform", "win32", "build", "--arch", $Arch)
if ($Clean)     { $cmdArgs += "--clean" }
if ($Run)       { $cmdArgs += "--run" }
# 默认交付构建已接入运行时; -NoPython 才退回轻量桩构建 (与 fsos.py 语义一致)。
# 保留 -WithPython 开关仅为向后兼容, 其行为与默认一致。
if ($NoPython)   { $cmdArgs += "--no-python" }

Write-Host ("[build-mingw] Forwarding to fsos.py {0} ..." -f ($cmdArgs -join ' ')) -ForegroundColor Cyan
& $py.Source $FsosPy @cmdArgs
exit $LASTEXITCODE
