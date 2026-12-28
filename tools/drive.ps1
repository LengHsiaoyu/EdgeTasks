[Console]::OutputEncoding=[Text.Encoding]::UTF8
Add-Type @"
using System;using System.Text;using System.Runtime.InteropServices;
public class F{
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr FindWindowW(string c,string t);
 [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h,int n);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
 [DllImport("user32.dll")] public static extern bool EnumWindows(EW cb,IntPtr l);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
 public delegate bool EW(IntPtr h,IntPtr l);
 public static IntPtr Panel(){IntPtr f=IntPtr.Zero;
  EnumWindows((h,l)=>{var cn=new StringBuilder(64);GetClassNameW(h,cn,64);
   if(cn.ToString()=="EdgeTasksPanel"){f=h;return false;}return true;},IntPtr.Zero);
  return f;}
}
"@
Add-Type -AssemblyName System.Windows.Forms
$panel=[F]::Panel()
if($panel -eq [IntPtr]::Zero){ Write-Output "NO_PANEL"; exit }
[F]::ShowWindow($panel,9) | Out-Null  # SW_RESTORE
[F]::SetForegroundWindow($panel) | Out-Null
Start-Sleep 1
# Ctrl+N 打开新建任务表单
[System.Windows.Forms.SendKeys]::SendWait("^n")
Start-Sleep 1
# 表单标题框已聚焦: 输入中文标题, Enter 保存
[System.Windows.Forms.SendKeys]::SendWait("提交实验报告")
Start-Sleep 1
[System.Windows.Forms.SendKeys]::SendWait("{ENTER}")
Start-Sleep 2
# 再建第二个主任务
$panel2=[F]::Panel()
[F]::SetForegroundWindow($panel2) | Out-Null
Start-Sleep 1
[System.Windows.Forms.SendKeys]::SendWait("^n")
Start-Sleep 1
[System.Windows.Forms.SendKeys]::SendWait("准备组会幻灯片")
Start-Sleep 1
[System.Windows.Forms.SendKeys]::SendWait("{ENTER}")
Start-Sleep 2
Write-Output "KEYS_SENT"
# 截图
Add-Type -AssemblyName System.Drawing
$bmp = New-Object System.Drawing.Bitmap 1920,1080
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen(0,0,0,0,$bmp.Size)
$loc = Join-Path $env:TEMP 'edge-tasks.png'
$bmp.Save($loc); $g.Dispose(); $bmp.Dispose()
Copy-Item $loc '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\panel-tasks.png' -Force
Write-Output "SHOT_OK"
