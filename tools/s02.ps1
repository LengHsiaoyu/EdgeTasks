$ErrorActionPreference = 'Continue'
[Console]::OutputEncoding = [Text.Encoding]::UTF8
$exeDir = Join-Path $env:TEMP ('edge-copy-' + [guid]::NewGuid().ToString('N').Substring(0,8))
$demo = Join-Path $env:TEMP ('拾边清单 演示数据 测试')
New-Item -ItemType Directory -Path $exeDir | Out-Null
New-Item -ItemType Directory -Path $demo | Out-Null
Copy-Item '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\win\EdgeTasks.exe' $exeDir
$exe = Join-Path $exeDir 'EdgeTasks.exe'
$p = Start-Process -FilePath $exe -ArgumentList @('--data-dir', $demo) -PassThru
Start-Sleep 4
$alive = Get-Process -Id $p.Id -ErrorAction SilentlyContinue
Write-Output ("EXEDIR=" + $exeDir)
Write-Output ("DEMO=" + $demo)
Write-Output ("PID=" + $p.Id + " RUNNING=" + [bool]$alive)
# S02: 无效显式目录必须报错且不回落
$bad = Start-Process -FilePath $exe -ArgumentList @('--data-dir', (Join-Path $env:TEMP '不存在的路径XYZ')) -PassThru
Start-Sleep 2
$badAlive = Get-Process -Id $bad.Id -ErrorAction SilentlyContinue
Write-Output ("BAD_DIR_REJECTED=" + (-not [bool]$badAlive))
# S08: 重复启动必须让位 (单实例)
$dup = Start-Process -FilePath $exe -ArgumentList @('--data-dir', $demo) -PassThru
Start-Sleep 2
$dupAlive = Get-Process -Id $dup.Id -ErrorAction SilentlyContinue
Write-Output ("SECOND_INSTANCE_EXITED=" + (-not [bool]$dupAlive))
$procs = @(Get-Process EdgeTasks -ErrorAction SilentlyContinue)
Write-Output ("PROC_COUNT=" + $procs.Count)
# 截图
Add-Type -AssemblyName System.Drawing,System.Windows.Forms
$vs = [System.Windows.Forms.SystemInformation]::VirtualScreen
$bmp = New-Object System.Drawing.Bitmap $vs.Width, $vs.Height
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($vs.X, $vs.Y, 0, 0, $bmp.Size)
$shot = Join-Path $env:TEMP 'edge-s02-panel.png'
$bmp.Save($shot)
$g.Dispose(); $bmp.Dispose()
Copy-Item $shot '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\s02-panel.png'
Write-Output ("SHOT=" + $shot)
