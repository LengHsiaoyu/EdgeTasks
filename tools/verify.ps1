[Console]::OutputEncoding=[Text.Encoding]::UTF8
$exe = Join-Path $env:TEMP 'edge-run\EdgeTasks.exe'
# --- 重启持久化 (ASCII 目录, 同 UUID 不重建) ---
Get-Process EdgeTasks -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep 1
$ascii = Join-Path $env:TEMP 'edge-demo-ascii'
$p = Start-Process -FilePath $exe -ArgumentList @('--data-dir',$ascii) -PassThru
Start-Sleep 4
Write-Output ("RESTART_RUNNING=" + [bool](Get-Process -Id $p.Id -EA SilentlyContinue))
Get-Process EdgeTasks -EA SilentlyContinue | Stop-Process -Force
Start-Sleep 1
# --- 中文+空格目录 ---
$cn = Join-Path $env:TEMP '拾边清单 演示 测试'
if (Test-Path $cn) { Remove-Item -Recurse -Force $cn }
New-Item -ItemType Directory -Force -Path $cn | Out-Null
$p2 = Start-Process -FilePath $exe -ArgumentList @('--data-dir',$cn) -PassThru
Start-Sleep 4
$alive2 = [bool](Get-Process -Id $p2.Id -EA SilentlyContinue)
Write-Output ("CN_RUNNING=" + $alive2)
if ($alive2) {
  Add-Type -AssemblyName System.Drawing
  $bmp = New-Object System.Drawing.Bitmap 1920,1080
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen(0,0,0,0,$bmp.Size)
  $loc = Join-Path $env:TEMP 'edge-cn.png'
  $bmp.Save($loc); $g.Dispose(); $bmp.Dispose()
  Copy-Item $loc '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\panel-cn.png' -Force
  Write-Output "CN_SHOT_SAVED"
}
Write-Output ("CN_DB=" + (Test-Path (Join-Path $cn 'tasks.db')))
Get-ChildItem -Force $cn | ForEach-Object { Write-Output ("  " + $_.Name + " " + $_.Length) }
