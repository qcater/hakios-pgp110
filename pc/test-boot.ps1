<#
  PGP110 一键测试（Windows PowerShell）

  它做四件事：
    1. 找到 adb / fastboot（PATH 里没有就去常见目录找）
    2. 从手机里把镜像拉到电脑（手机开着 USB 调试时用 adb pull；已在电脑上就跳过）
    3. 重启进 bootloader，把镜像喂给 fastboot
    4. 告诉你屏幕上该看什么，并把过程记到 test-boot.log

  用法（在 pc 目录里打开 PowerShell）：
    .\test-boot.ps1                 # 默认：fastboot boot，纯内存，不写盘
    .\test-boot.ps1 -Mode flash     # 刷到 boot 分区（会写盘，会先问一次）
    .\test-boot.ps1 -Mode recover   # 回 Android（卡住时用这个）
    .\test-boot.ps1 -Mode check     # 只看设备、文件和镜像头，不动手机

  说明：
    * boot 模式优先用 boot-v5-v2.img（v2 头）；被拒时自动再试 boot-v5.img（v4 头）
    * flash 模式写 boot 分区，回退靠刷回原厂 boot 或切槽，确认后再用
    * 镜像头会被校验（前 8 字节必须是 ANDROID!），不对就不动手
#>
[CmdletBinding()]
param(
    [ValidateSet('boot', 'flash', 'recover', 'check')]
    [string]$Mode = 'boot',

    # 不给就自己找
    [string]$Adb,
    [string]$Fastboot,

    # 手机上的目录（adb pull 从这里取）
    [string]$PhoneDir = '/sdcard/Download/DSH-Go',

    # 不用再问
    [switch]$Yes
)

# 原生程序（adb/fastboot）把进度写到 stderr，合并进管道时不该被当成致命错误：
# 这里用 Continue，失败只看退出码（Run 里判断）。
$ErrorActionPreference = 'Continue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$log  = Join-Path $here 'test-boot.log'

function Say([string]$Text, [string]$Colour = 'Gray') {
    Write-Host $Text -ForegroundColor $Colour
    Add-Content -Path $log -Value $Text -Encoding UTF8
}

function Step([string]$Text) { Say ""; Say "== $Text" 'Cyan' }

function Find-Tool([string]$Name, [string]$Given) {
    if ($Given) {
        if (Test-Path $Given) { return (Resolve-Path $Given).Path }
        throw "指定了 ${Name}，但文件不存在：$Given"
    }
    $found = Get-Command $Name -ErrorAction SilentlyContinue
    if ($found) { return $found.Source }
    $candidates = @(
        "$env:LOCALAPPDATA\Android\Sdk\platform-tools\$Name.exe",
        "$env:ProgramFiles\platform-tools\$Name.exe",
        "$env:ProgramFiles\Android\platform-tools\$Name.exe",
        "C:\platform-tools\$Name.exe",
        "$here\$Name.exe",
        "$here\platform-tools\$Name.exe"
    )
    foreach ($c in $candidates) { if (Test-Path $c) { return (Resolve-Path $c).Path } }
    return $null
}

function Run([string]$Exe, [string[]]$Arguments, [switch]$AllowFail) {
    $line = "$Exe $($Arguments -join ' ')"
    Say "`$ $line" 'DarkGray'
    $out = & $Exe @Arguments 2>&1 | ForEach-Object { $_.ToString() }
    $code = $LASTEXITCODE
    foreach ($l in $out) { Say "  $l" }
    if ($code -ne 0 -and -not $AllowFail) {
        throw "命令失败（退出码 $code）：$line"
    }
    return [pscustomobject]@{ Output = ($out -join "`n"); Code = $code }
}

function Test-ImageHeader([string]$Path) {
    if (-not (Test-Path $Path)) { return @{ Ok = $false; Error = "文件不存在" } }
    $bytes = [System.IO.File]::ReadAllBytes($Path)
    if ($bytes.Length -lt 48) { return @{ Ok = $false; Error = "文件太短" } }
    $magic = [System.Text.Encoding]::ASCII.GetString($bytes, 0, 8)
    if ($magic -ne 'ANDROID!') { return @{ Ok = $false; Error = "不是 Android boot 镜像（头是 '$magic'）" } }
    return @{
        Ok      = $true
        Version = [BitConverter]::ToUInt32($bytes, 40)
        Kernel  = [BitConverter]::ToUInt32($bytes, 8)
        MB      = [math]::Round((Get-Item $Path).Length / 1MB, 1)
    }
}

function Wait-ForFastboot([object]$Fb, [int]$Seconds = 120) {
    Say "等手机进 bootloader（最多 $Seconds 秒）……" 
    for ($i = 0; $i -lt $Seconds; $i += 2) {
        $r = Run $Fb @('devices') -AllowFail
        if ($r.Output -match '\bfastboot\b') { Say "找到：$($r.Output -replace "`r?`n", ' ')" 'Green'; return $true }
        Start-Sleep -Seconds 2
    }
    return $false
}

function Wait-ForAdb([object]$Ad, [int]$Seconds = 60) {
    for ($i = 0; $i -lt $Seconds; $i += 2) {
        $r = Run $Ad @('devices') -AllowFail
        if ($r.Output -match '\bdevice\b') { return $true }
        Start-Sleep -Seconds 2
    }
    return $false
}

function Get-Image([object]$Ad, [string]$Name) {
    $local = Join-Path $here $Name
    if (Test-Path $local) {
        if ((Test-ImageHeader $local).Ok) { Say "  用电脑上已有的 $Name" 'DarkGray'; return $local }
        Say "  电脑上的 $Name 头不对，重新拉" 'Yellow'
    }
    if (-not $Ad) { return $null }
    Say "从手机拉 $PhoneDir/$Name ……"
    $out = Run $Ad @('pull', "$PhoneDir/$Name", $local) -AllowFail
    if (Test-Path $local) { return $local }
    return $null
}

# ---------------------------------------------------------------- 开始

Set-Content -Path $log -Value "PGP110 一键测试  $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')  模式=$Mode" -Encoding UTF8

$AdbPath = Find-Tool 'adb' $Adb
$FbPath  = Find-Tool 'fastboot' $Fastboot

Say "电脑：$env:COMPUTERNAME    $([System.Environment]::OSVersion.VersionString)" 'DarkGray'
Say "adb：$(if ($AdbPath) { $AdbPath } else { '（没找到）' })" 'DarkGray'
Say "fastboot：$(if ($FbPath) { $FbPath } else { '（没找到）' })" 'DarkGray'

if ($Mode -eq 'check') {
    Step '设备'
    if ($AdbPath) { Run $AdbPath @('version') -AllowFail | Out-Null; Run $AdbPath @('devices') -AllowFail | Out-Null }
    if ($FbPath)  { Run $FbPath  @('devices') -AllowFail | Out-Null }
    Step '手机里的镜像'
    if ($AdbPath) { Run $AdbPath @('shell', "ls -l $PhoneDir") -AllowFail | Out-Null }
    Step '电脑里已有的镜像'
    Get-ChildItem $here -Filter 'boot-*.img' -ErrorAction SilentlyContinue | ForEach-Object {
        $h = Test-ImageHeader $_.FullName
        if ($h.Ok) { Say ("  {0}: v{1}, 内核 {2} 字节, {3} MB" -f $_.Name, $h.Version, $h.Kernel, $h.MB) 'Green' }
        else { Say "  $($_.Name): $($h.Error)" 'Red' }
    }
    Say ""
    Say "check 模式看完就停，没动手机。" 'Green'
    return
}

if (-not $FbPath) { throw "找不到 fastboot。装 platform-tools，或用 -Fastboot 指定路径。" }

# ---- recover：回 Android
if ($Mode -eq 'recover') {
    Step '回 Android'
    $r = Run $FbPath @('devices') -AllowFail
    if ($r.Output -match '\bfastboot\b') {
        Run $FbPath @('reboot') -AllowFail | Out-Null
        Say "已发送重启。" 'Green'
    } else {
        Say "没有看到 fastboot 设备。" 'Yellow'
        Say "长按电源键 10 秒强制重启；还不行就进 fastboot（音量下+电源）。" 'Yellow'
    }
    return
}

# ---- 取镜像
$image = $null
$adb = $null
if ($AdbPath) {
    $r = Run $AdbPath @('devices') -AllowFail
    if ($r.Output -match '\bdevice\b') { $adb = $AdbPath; Say "手机在 Android 里，USB 调试可用。" 'Green' }
    elseif ($r.Output -match 'unauthorized') { Say "adb 未授权：先在手机上点『允许』。" 'Yellow' }
    elseif ($r.Output -match 'offline')     { Say "adb 显示 offline：拔插一次数据线。" 'Yellow' }
}

$wanted = if ($Mode -eq 'boot') { @('boot-v5-v2.img', 'boot-v5.img') } else { @('boot-v5.img') }
foreach ($name in $wanted) {
    $image = Get-Image $adb $name
    if ($image) { break }
}
if (-not $image) {
    Say ""
    Say "没拿到镜像。两个办法：" 'Red'
    Say "  1) 手机开着 USB 调试，镜像在 $PhoneDir，重跑一次（脚本会自己 adb pull）" 'Red'
    Say "  2) 把 boot-v5.img / boot-v5-v2.img 手动放到：$here" 'Red'
    throw "没有镜像，停。"
}
$hdr = Test-ImageHeader $image
if (-not $hdr.Ok) { throw "镜像头不对：$($hdr.Error)" }
Say "镜像：$image" 'Green'
Say "  头版本 v$($hdr.Version)，内核 $($hdr.Kernel) 字节，文件 $($hdr.MB) MB"

# ---- 进 bootloader
Step '重启进 bootloader'
if ($adb) {
    Run $adb @('reboot', 'bootloader') -AllowFail | Out-Null
} else {
    Say "手机不在 Android 里：请手动进 fastboot（音量下 + 电源），脚本会等。" 'Yellow'
}
if (-not (Wait-ForFastboot $FbPath)) {
    throw "120 秒内没看到 fastboot 设备。检查数据线、驱动，或手动进 fastboot 再跑一次。"
}

# ---- 刷 / 启动
if ($Mode -eq 'boot') {
    Step "fastboot boot（纯内存，不写盘）：$(Split-Path -Leaf $image)"
    $r = Run $FbPath @('boot', $image) -AllowFail
    if ($r.Code -ne 0) {
        Say "这次被拒：$($r.Output)" 'Yellow'
        $other = Join-Path $here 'boot-v5.img'
        if ((Split-Path -Leaf $image) -ne 'boot-v5.img' -and (Test-Path $other)) {
            Say "换 v4 头再试一次……" 'Yellow'
            $r = Run $FbPath @('boot', $other) -AllowFail
        }
    }
    if ($r.Code -ne 0) {
        Say "fastboot boot 没成功。改用 flash 模式：.\test-boot.ps1 -Mode flash" 'Red'
        throw "启动失败。"
    }
} else {
    Step "刷到 boot 分区：$(Split-Path -Leaf $image)"
    Say "这会写盘。回退要靠原厂 boot 镜像或切槽。" 'Yellow'
    if (-not $Yes) {
        $answer = Read-Host "确认刷入？输入 YES 继续"
        if ($answer -ne 'YES') { Say "取消，什么都没写。" 'Green'; return }
    }
    Run $FbPath @('flash', 'boot', $image) | Out-Null
    Run $FbPath @('reboot') -AllowFail | Out-Null
}

# ---- 看屏幕
Step '看屏幕'
Say ""
Say "  白条纹           → 固件执行了" 'Green'
Say "  左上角红块       → 固件执行了，但没找到 payload" 'Yellow'
Say "  左上角绿块       → 找到了 payload" 'Green'
Say "  左上角黄块       → loader.efi 加载失败" 'Yellow'
Say "  左上角青块       → 正在启动 loader" 'Green'
Say "  还是 OnePlus logo → 连 BootShim 都没跑" 'Red'
Say "  黑屏 / 自己重启   → 执行了但早崩" 'Red'
Say ""
Say "文字可能出不来（UEFI 控制台没起来也算正常），以颜色为准。" 'DarkGray'
Say "拍一张照片，回来按颜色告诉我。" 'Cyan'
Say ""
Say "如果卡住不动：" 'Gray'
Say "  .\test-boot.ps1 -Mode recover      # 脚本帮你重启" 'Gray'
Say "  或者长按电源键 10 秒" 'Gray'
Say ""
Say "日志：$log" 'DarkGray'
