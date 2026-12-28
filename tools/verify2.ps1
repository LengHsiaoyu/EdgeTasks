[Console]::OutputEncoding=[Text.Encoding]::UTF8
Get-Process EdgeTasks -EA SilentlyContinue | Stop-Process -Force
Start-Sleep 1
$exe = Join-Path $env:TEMP 'edge-run\EdgeTasks.exe'
$cn = Join-Path $env:TEMP '拾边清单 演示 测试'
if (Test-Path $cn) { Remove-Item -Recurse -Force $cn }
New-Item -ItemType Directory -Force -Path $cn | Out-Null
# 手工加引号, 让 app 收到带空格的完整路径
$argLine = '--data-dir "' + $cn + '"'
$p = Start-Process -FilePath $exe -ArgumentList $argLine -PassThru
Start-Sleep 4
Write-Output ("CN_RUNNING=" + [bool](Get-Process -Id $p.Id -EA SilentlyContinue))
Write-Output ("CN_DB=" + (Test-Path (Join-Path $cn 'tasks.db')))
if (Test-Path (Join-Path $cn 'tasks.db')) {
  Add-Type -AssemblyName System.Drawing
  $bmp = New-Object System.Drawing.Bitmap 1920,1080
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen(0,0,0,0,$bmp.Size)
  $loc = Join-Path $env:TEMP 'edge-cn2.png'
  $bmp.Save($loc); $g.Dispose(); $bmp.Dispose()
  Copy-Item $loc '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\panel-cn.png' -Force
  Write-Output "CN_SHOT_OK"
}
