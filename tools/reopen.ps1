[Console]::OutputEncoding=[Text.Encoding]::UTF8
# 关闭
Get-Process EdgeTasks -EA SilentlyContinue | Stop-Process -Force
Start-Sleep 2
# 用同一目录重开
$exe = Join-Path $env:TEMP 'edge-run\EdgeTasks.exe'
$cn = Join-Path $env:TEMP '拾边清单 演示 测试'
$argLine = '--data-dir "' + $cn + '"'
$p = Start-Process -FilePath $exe -ArgumentList $argLine -PassThru
Start-Sleep 4
Write-Output ("REOPEN_RUNNING=" + [bool](Get-Process -Id $p.Id -EA SilentlyContinue))
Add-Type -AssemblyName System.Drawing
$bmp = New-Object System.Drawing.Bitmap 1920,1080
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen(0,0,0,0,$bmp.Size)
$loc = Join-Path $env:TEMP 'edge-reopen.png'
$bmp.Save($loc); $g.Dispose(); $bmp.Dispose()
Copy-Item $loc '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\panel-reopen.png' -Force
Write-Output "SHOT_OK"
