[Console]::OutputEncoding=[Text.Encoding]::UTF8
Add-Type @"
using System;using System.Text;using System.Runtime.InteropServices;
public class W{
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
 [DllImport("user32.dll")] public static extern int GetWindowTextW(IntPtr h,StringBuilder s,int n);
 [DllImport("user32.dll")] public static extern int GetWindowTextLengthW(IntPtr h);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h,out R r);
 public delegate bool EnumProc(IntPtr h,IntPtr l);
 public struct R{public int l,t,r,b;}
 public static void Run(uint target){
  EnumWindows((h,l)=>{uint pid;GetWindowThreadProcessId(h,out pid);
   if(pid==target&&IsWindowVisible(h)){var sb=new StringBuilder(256);GetWindowTextW(h,sb,256);
    R rc;GetWindowRect(h,out rc);
    Console.WriteLine("WIN title=["+sb.ToString()+"] pid="+pid+" rect="+rc.l+","+rc.t+","+rc.r+","+rc.b+" w="+(rc.r-rc.l)+" h="+(rc.b-rc.t));}
   return true;},IntPtr.Zero);
 }
}
"@
$procs = Get-Process EdgeTasks -ErrorAction SilentlyContinue
foreach($p in $procs){ Write-Output ("=== EdgeTasks PID " + $p.Id + " MainWindowHandle=" + $p.MainWindowHandle); [W]::Run([uint32]$p.Id) }
Write-Output "=== data dir ==="
$demo = Join-Path $env:TEMP '拾边清单 演示数据 测试'
Get-ChildItem -Force $demo | Select-Object Name,Length | Format-Table -AutoSize | Out-String
