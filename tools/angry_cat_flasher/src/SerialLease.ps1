$ErrorActionPreference='Stop'
$folder=(Get-Location).Path
$parentId=[int]$env:CD_LEASE_PID
$worker={
    param([string]$folder,[int]$parentId,[bool]$mustRestart=$false)
    $ErrorActionPreference='Stop'
    function Signal([string]$name,[string]$value) {
        $path=Join-Path $folder $name
        [IO.File]::WriteAllText($path+'.new',$value)
        [IO.File]::Move($path+'.new',$path)
    }
    function ParentAlive([int]$id,[string]$name) {
        $p=Get-Process -Id $id -ErrorAction SilentlyContinue
        return ($null -ne $p -and $p.ProcessName -eq $name)
    }
    $restart=$mustRestart
    $locked=$false
    $session=[Diagnostics.Process]::GetCurrentProcess().SessionId
    $owner=Get-Process -Id $parentId -ErrorAction Stop
    $ownerName=$owner.ProcessName
    $mutex=[Threading.Mutex]::new($false,'Local\CoverDesk.Telemetry')
    try {
        $root=Join-Path $env:LOCALAPPDATA 'CoverDesk\Windows'
        $v=[version]([IO.File]::ReadAllText((Join-Path $root 'current')).Trim())
        $exe=Join-Path $root "$v\CoverDesk.exe"
        if([Reflection.AssemblyName]::GetAssemblyName($exe).Version -ne $v){throw 'Unexpected Cover Desk version'}
        $hosts=@(Get-CimInstance Win32_Process -Filter "Name='CoverDesk.exe' AND SessionId=$session" |
            Where-Object { $_.ExecutablePath -eq $exe -and $_.CommandLine -match '\s--sync\s*$' })
        if($hosts.Count -gt 1){throw 'Multiple Cover Desk services'}
        if($hosts.Count -eq 1){
            $service=Get-Process -Id $hosts[0].ProcessId
            $event=[Threading.EventWaitHandle]::OpenExisting('Local\CoverDesk.Telemetry.Stop')
            try {
                if($service.HasExited -or $event.WaitOne(0)){throw 'Cover Desk is transitioning'}
                [void]$event.Set()
                $restart=$true
            }finally{$event.Dispose()}
            if(!$service.WaitForExit(9000)){throw 'Cover Desk did not release the device'}
        }
        try {$locked=$mutex.WaitOne(6000)}catch [Threading.AbandonedMutexException] {$locked=$true}
        if(!$locked){throw 'Cover Desk telemetry busy'}
        if(!(ParentAlive $parentId $ownerName)){throw 'Flasher exited'}
        Signal ready "session=$session paused=$restart"
        while(!(Test-Path (Join-Path $folder 'release')) -and (ParentAlive $parentId $ownerName)){Start-Sleep -Milliseconds 200}
    } catch {
        Signal error ($_.Exception.GetBaseException().Message)
    } finally {
        if($locked){$mutex.ReleaseMutex()}
        $mutex.Dispose()
        if($restart){
            try{
                $child=Start-Process -FilePath $exe -ArgumentList '--sync' -WorkingDirectory (Split-Path $exe) -PassThru
                $resumed=$false
                for($n=0;$n -lt 80;$n++){
                    $event=$null
                    if([Threading.EventWaitHandle]::TryOpenExisting('Local\CoverDesk.Telemetry.Stop',[ref]$event)){
                        try{$resumed=!$event.WaitOne(0)}finally{$event.Dispose()}
                        if($resumed){break}
                    }
                    Start-Sleep -Milliseconds 100
                }
                if(!$resumed){throw 'Cover Desk did not restart'}
            }catch{if(!(Test-Path (Join-Path $folder 'error'))){Signal error $_.Exception.Message}}
        }
        Signal done "session=$session restored=$restart"
    }
}
try {
    $root=Join-Path $env:LOCALAPPDATA 'CoverDesk\Windows'
    $version=[version]([IO.File]::ReadAllText((Join-Path $root 'current')).Trim())
    $exe=Join-Path $root "$version\CoverDesk.exe"
    $sid=[Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    $services=@(Get-CimInstance Win32_Process -Filter "Name='CoverDesk.exe'" |
        Where-Object {$_.ExecutablePath -eq $exe -and $_.CommandLine -match '\s--sync\s*$'})
    if($services.Count -gt 1){throw 'Multiple active Cover Desk sessions'}
    $current=[Diagnostics.Process]::GetCurrentProcess().SessionId
    $admin=([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
    $serviceElevated=$false
    $mustRestart=$false
    if($admin -and $services.Count -eq 1 -and $services[0].SessionId -eq $current){
        $ev=$null
        if([Threading.EventWaitHandle]::TryOpenExisting('Local\CoverDesk.Telemetry.Stop',[ref]$ev)){
            try {
                $ownerSid=$ev.GetAccessControl().GetOwner([Security.Principal.SecurityIdentifier]).Value
                $serviceElevated=($ownerSid -eq 'S-1-5-32-544')
            } catch {} finally {$ev.Dispose()}
        }
    }
    if(!$services.Count -or ($services[0].SessionId -eq $current -and !$admin)){
        & $worker $folder $parentId
    }else{
        $service=$services[0]
        if((Invoke-CimMethod -InputObject $service -MethodName GetOwnerSid).Sid -ne $sid){throw 'Different Windows user'}
        if($serviceElevated){
            $svc=Get-Process -Id $service.ProcessId -ErrorAction Stop
            $ev=[Threading.EventWaitHandle]::OpenExisting('Local\CoverDesk.Telemetry.Stop')
            try {
                if($svc.HasExited -or $ev.WaitOne(0)){throw 'Cover Desk is transitioning'}
                [void]$ev.Set()
                $mustRestart=$true
            } finally {$ev.Dispose()}
            if(!$svc.WaitForExit(9000)){throw 'Cover Desk did not release the device'}
        }
        # Run only in the verified owner's existing desktop. No stored password,
        # trigger, elevated task or persistent registration.
        $name='CoverDesk-Port-'+[guid]::NewGuid().ToString('N')
        $code='& {'+$worker.ToString()+"} '"+$folder.Replace("'","''")+"' "+$parentId+' $'+$mustRestart.ToString().ToLowerInvariant()
        $encoded=[Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($code))
        $scheduler=New-Object -ComObject Schedule.Service
        $scheduler.Connect()
        $tasks=$scheduler.GetFolder('\')
        $task=$scheduler.NewTask(0)
        $task.Principal.UserId=$sid
        $task.Principal.LogonType=3
        $task.Principal.RunLevel=0
        $task.Settings.Hidden=$true
        $task.Settings.DisallowStartIfOnBatteries=$false
        $task.Settings.StopIfGoingOnBatteries=$false
        $task.Settings.ExecutionTimeLimit='PT0S'
        $action=$task.Actions.Create(0)
        $action.Path="$PSHOME\powershell.exe"
        $action.Arguments="-NoProfile -WindowStyle Hidden -NonInteractive -EncodedCommand $encoded"
        $registered=$tasks.RegisterTaskDefinition($name,$task,2,$sid,$null,3)
        try {
            $job=$registered.RunEx($null,4,[int]$service.SessionId,$null)
            $started=[Diagnostics.Stopwatch]::StartNew()
            while(!(Test-Path (Join-Path $folder 'done'))){
                Start-Sleep -Milliseconds 250
                if(Test-Path (Join-Path $folder 'done')){break}
                $st=$registered.State
                if($st -notin @(2,4) -and ($st -ne 3 -or $started.ElapsedMilliseconds -ge 5000)){throw 'Desktop guard stopped'}
            }
        } finally {$tasks.DeleteTask($name,0)}
    }
} catch {
    if(!(Test-Path (Join-Path $folder 'error'))){[IO.File]::WriteAllText((Join-Path $folder 'error'),$_.Exception.GetBaseException().Message)}
    exit 1
}
