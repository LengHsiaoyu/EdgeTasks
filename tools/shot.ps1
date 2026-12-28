[Console]::OutputEncoding=[Text.Encoding]::UTF8
$p = Get-Process EdgeTasks -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $p) { Write-Output "NO_PROCESS"; exit }
Write-Output ("PID=" + $p.Id)
Add-Type -AssemblyName System.Drawing
$b = [System.Windows.Forms.Screen] 2>$null
$vs = New-Object System.Drawing.Rectangle 0,0,1920,1080
$bmp = New-Object System.Drawing.Bitmap 1920,1080
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen(0,0,0,0,$bmp.Size)
$local = Join-Path $env:TEMP 'edge-shot.png'
$bmp.Save($local); $g.Dispose(); $bmp.Dispose()
Copy-Item $local '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\panel-ascii.png' -Force
Write-Output "SHOT_SAVED"
Add-Type @"
using System;using System.Text;using System.Runtime.InteropServices;
public class W{
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
 [DllImport("user32.dll")] public static extern int GetWindowTextW(IntPtr h,StringBuilder s,int n);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h,out RECT rc);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
 public delegate bool EnumProc(IntPtr h,IntPtr l);
 public struct RECT{public int left,top,right,bottom;}
 public static void Run(uint target){
  EnumWindows((h,l)=>{uint pid;GetWindowThreadProcessId(h,out pid);
   if(pid==target){var sb=new StringBuilder(256);GetWindowTextW(h,sb,256);
    var cn=new StringBuilder(256);GetClassNameW(h,cn,256);
    RECT rc;GetWindowRect(h,out rc);
    Console.WriteLine("WIN vis="+IsWindowVisible(h)+" ["+sb.ToString()+"] cls="+cn.ToString()+" "+(rc.right-rc.left)+"x"+(rc.bottom-rc.top)+" @"+rc.left+","+rc.top);}
   return true;},IntPtr.Zero);
 }
}
"@
[W]::Run([uint32]$p.Id)
Write-Output "=== data dir ==="
Get-ChildItem -Force (Join-Path $env:TEMP 'edge-demo-ascii') | ForEach-Object { Write-Output ($_.Name + " " + $_.Length) }
