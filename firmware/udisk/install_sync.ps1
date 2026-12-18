$ErrorActionPreference = 'Stop'
# 从 PowerShell 7 或集成终端启动 CMD 时，Windows PowerShell 5.1 有时继承了不兼容的模块。
$env:PSModulePath = "$PSHOME\Modules;$env:ProgramFiles\WindowsPowerShell\Modules;$env:PSModulePath"
$installRoot = Join-Path $env:LOCALAPPDATA 'CodexPetHost'
$archive = Join-Path $PSScriptRoot 'host.zip'
$startup = [Environment]::GetFolderPath('Startup')
$linkPath = Join-Path $startup 'CodexPet 消息同步.lnk'

function Find-Python {
    $candidates = @()
    if (Get-Command py.exe -ErrorAction SilentlyContinue) {
        $candidates += ,@('py.exe', '-3')
    }
    $registered = 'HKCU:\Software\Python\PythonCore', 'HKLM:\Software\Python\PythonCore'
    foreach ($key in Get-ChildItem $registered -ErrorAction SilentlyContinue) {
        $path = Get-ItemPropertyValue ($key.PSPath + '\InstallPath') 'ExecutablePath' -ErrorAction SilentlyContinue
        if ($path) { $candidates += ,@($path) }
    }
    $python = Get-Command python.exe -ErrorAction SilentlyContinue
    if ($python -and $python.Source -notlike '*\Microsoft\WindowsApps\*') {
        $candidates += ,@($python.Source)
    }
    foreach ($candidate in $candidates) {
        $exe = $candidate[0]
        $arguments = @($candidate | Select-Object -Skip 1)
        if (!(Get-Command $exe -ErrorAction SilentlyContinue)) { continue }
        try { $result = & $exe @arguments -c 'import sys, tkinter, venv, ensurepip; assert sys.version_info >= (3,10); print(sys.executable)' 2>$null }
        catch { continue }
        if ($LASTEXITCODE -eq 0 -and $result) {
            $exePath = (@($result) | ForEach-Object { "$_".Trim() } | Where-Object { $_ }) | Select-Object -Last 1
            if ($exePath -and (Test-Path -LiteralPath $exePath)) { return $exePath }
        }
    }
}

$mutex = New-Object Threading.Mutex($false, 'Local\CodexPetUsbInstall')
try {
    try { $locked = $mutex.WaitOne(0) }
    catch [Threading.AbandonedMutexException] { $locked = $true }
    if (!$locked) { throw '另一个安装窗口正在运行。' }
    $version = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash
    $release = Join-Path $installRoot $version
    New-Item -ItemType Directory -Path $installRoot -Force | Out-Null
    if (!(Test-Path -LiteralPath $release)) {
        $stage = Join-Path $installRoot ([Guid]::NewGuid().ToString())
        try {
            Expand-Archive -LiteralPath $archive -DestinationPath $stage
            Move-Item -LiteralPath $stage -Destination $release
        } finally {
            if ((Test-Path -LiteralPath $stage) -and
                [IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($stage)) -eq [IO.Path]::GetFullPath($installRoot)) {
                Remove-Item -LiteralPath $stage -Recurse -Force
            }
        }
    }

    $venv = Join-Path $release '.host_venv'
    $python = Join-Path $venv 'Scripts\python.exe'
    if (!(Test-Path -LiteralPath $python)) {
        $base = Find-Python
        if (!$base -and (Get-Command winget.exe -ErrorAction SilentlyContinue)) {
            Write-Host '正在为当前用户安装 Python 3.13…'
            & winget.exe install --id Python.Python.3.13 --exact --source winget --scope user --accept-source-agreements --accept-package-agreements
            $base = Find-Python
        }
        if (!$base) { throw '请安装带 Tcl/Tk 和 pip 的 Python 3.10 或更新版本，再次双击安装脚本。' }
        & $base -m venv $venv
        if ($LASTEXITCODE -ne 0) { throw '创建 Python 环境失败。' }
    }
    $tools = Join-Path $release 'tools'
    & $python -m pip install --disable-pip-version-check -r (Join-Path $tools 'requirements-host.txt')
    if ($LASTEXITCODE -ne 0) { throw '安装同步程序依赖失败。请检查网络后重试。' }
    Push-Location -LiteralPath $tools
    try {
        & $python -c 'import serial, tkinter, codex_host_ui, codex_desktop_ui, pywinauto'
        if ($LASTEXITCODE -ne 0) { throw '同步程序加载失败。' }
    } finally { Pop-Location }

    $pythonw = Join-Path $venv 'Scripts\pythonw.exe'
    $script = Join-Path $tools 'codex_host_ui.py'
    $arguments = '"' + $script + '" --headless'
    $shell = New-Object -ComObject WScript.Shell
    $link = $shell.CreateShortcut($linkPath)
    $link.TargetPath = $pythonw
    $link.Arguments = $arguments
    $link.WorkingDirectory = $tools
    $link.Description = '登录 Windows 后同步 CodexPet 消息和 Token'
    $link.Save()
    $saved = $shell.CreateShortcut($linkPath)
    if ($saved.TargetPath -ne $pythonw -or $saved.Arguments -ne $arguments -or $saved.WorkingDirectory -ne $tools) {
        throw 'Windows 登录启动项校验失败。'
    }

    # 清理早期 PM2 安装流残留的登录自启项，避免下次登录同时拉起两份上位机。
    Remove-ItemProperty -Path 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -Name 'CodexPetHost' -ErrorAction SilentlyContinue
    if (Get-Command schtasks.exe -ErrorAction SilentlyContinue) {
        try {
            $prevPref = $ErrorActionPreference
            $ErrorActionPreference = 'Continue'
            & schtasks.exe /Query /TN 'CodexPetHost' *> $null
            if ($LASTEXITCODE -eq 0) {
                & schtasks.exe /Delete /TN 'CodexPetHost' /F *> $null
            }
        } catch {
        } finally {
            $ErrorActionPreference = $prevPref
        }
    }

    # 上位机持有文件锁和回环端口。已有实例时让它继续服务，新版本在下次登录启动。
    function Test-HostLock {
        & $python -c 'import sys, codex_host_ui as h; lock=h.SingleInstanceLock(); free=lock.acquire(); lock.release() if free else None; sys.exit(1 if free else 0)'
        return ($LASTEXITCODE -eq 0)
    }
    $alreadyRunning = $false
    Push-Location -LiteralPath $tools
    try {
        if (Test-HostLock) {
            $alreadyRunning = $true
        } else {
            $proc = Start-Process -FilePath $pythonw -ArgumentList $arguments -WorkingDirectory $tools -WindowStyle Hidden -PassThru
            $ready = $false
            for ($i = 0; $i -lt 20; $i++) {
                Start-Sleep -Milliseconds 350
                if ($proc.HasExited) { break }
                if (Test-HostLock) { $ready = $true; break }
            }
            if (!$ready) { throw '上位机未能启动，请查看用户目录 .codex_pet_host\logs\host.log。' }
        }
    } finally { Pop-Location }

    # 仅在新实例已接管时尽力清理历史版本目录，避免长期累积多份 .host_venv。
    if (!$alreadyRunning) {
        Get-ChildItem -LiteralPath $installRoot -Directory -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -ne $version -and $_.Name -match '^[0-9A-Fa-f]{64}$' } |
            ForEach-Object { Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction SilentlyContinue }
        Write-Host '消息同步程序已启动并正在运行。下次登录 Windows 后会自动启动。'
    } else {
        Write-Host '检测到已有消息同步实例正在运行。已更新登录启动项，新版本将在下次登录 Windows 后启用。'
    }
    Start-Sleep -Seconds 3
} finally {
    if ($locked) { $mutex.ReleaseMutex() }
    $mutex.Dispose()
}
