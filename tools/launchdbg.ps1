$demo = Join-Path $env:TEMP 'EdgeTasks-demo-1228'
Remove-Item (Join-Path $demo 'tasks.db.rebuild.log') -EA SilentlyContinue
$exe = Join-Path $env:TEMP 'edge-run\EdgeTasks.exe'
$p = Start-Process -FilePath $exe -ArgumentList @('--data-dir', $demo) -PassThru
Start-Sleep 5
Write-Output ("pid=" + $p.Id)
