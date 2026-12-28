[Console]::OutputEncoding=[Text.Encoding]::UTF8
$ProgressPreference='SilentlyContinue'
$log = '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\demo5.log'
function L($m){ Write-Output $m; Add-Content -Path $log -Value ((Get-Date -f HH:mm:ss)+' '+$m) }
Set-Content -Path $log -Value '' -Encoding UTF8
Add-Type -AssemblyName System.Windows.Forms,System.Drawing
Add-Type @"
using System;using System.Text;using System.Runtime.InteropServices;
public class U{
 [DllImport("user32.dll")] public static extern bool EnumWindows(EW cb,IntPtr l);
 [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr p,EW cb,IntPtr l);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr SetActiveWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h,int n);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h,StringBuilder s,int n);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h,out RECT rc);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h,ref POINT p);
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);
 [DllImport("user32.dll")] public static extern void mouse_event(uint f,uint dx,uint dy,uint d,IntPtr e);
 [DllImport("user32.dll")] public static extern void keybd_event(byte vk,byte sc,uint f,IntPtr e);
 [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
 public delegate bool EW(IntPtr h,IntPtr l);
 public struct POINT{public int x,y;}
 public struct RECT{public int left,top,right,bottom;}
 public static IntPtr ByClass(string cls){IntPtr f=IntPtr.Zero;
  EnumWindows((h,l)=>{if(IsWindowVisible(h)){var cn=new StringBuilder(64);GetClassNameW(h,cn,64);
   if(cn.ToString()==cls){f=h;return false;}}return true;},IntPtr.Zero);return f;}
 public static string Cls(IntPtr h){var cn=new StringBuilder(64);GetClassNameW(h,cn,64);return cn.ToString();}
 public static IntPtr FindChild(IntPtr parent,string clsPart){IntPtr f=IntPtr.Zero;
  EnumChildWindows(parent,(h,l)=>{if(f==IntPtr.Zero&&IsWindowVisible(h)&&Cls(h).ToLower().Contains(clsPart.ToLower())){f=h;return false;}return true;},IntPtr.Zero);return f;}
 public static void Fore(IntPtr h){keybd_event(0x12,0,0,IntPtr.Zero);keybd_event(0x12,0,2,IntPtr.Zero);
  ShowWindow(h,5); SetActiveWindow(h); SetForegroundWindow(h);}
 public static void ClickPt(int x,int y){SetCursorPos(x,y);System.Threading.Thread.Sleep(200);
  mouse_event(2,0,0,0,IntPtr.Zero);mouse_event(4,0,0,0,IntPtr.Zero);}
 public static void ClickClient(IntPtr h,double cx,double cy){
  double dpi=GetDpiForWindow(h); if(dpi==0)dpi=96;
  POINT p=new POINT();p.x=(int)(cx*dpi/96);p.y=(int)(cy*dpi/96);ClientToScreen(h,ref p);ClickPt(p.x,p.y);}
}
"@
function WaitWin($cls,$ms){ $t0=Get-Date; while(((Get-Date)-$t0).TotalMilliseconds -lt $ms){
  $h=[U]::ByClass($cls); if($h -ne [IntPtr]::Zero){return $h}; Start-Sleep -Milliseconds 200 } return [IntPtr]::Zero }
function Shot($name){
  $bmp = New-Object System.Drawing.Bitmap 1920,1080
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen(0,0,0,0,$bmp.Size)
  $tmp = Join-Path $env:TEMP ("shot-$name.png")
  $bmp.Save($tmp); $g.Dispose(); $bmp.Dispose()
  Copy-Item $tmp "\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\$name.png" -Force
  L "SHOT $name"
}
# --- 重启 (重载清理后的 DB) ---
Get-Process EdgeTasks -EA SilentlyContinue | Stop-Process -Force
Start-Sleep 2
$demo = Join-Path $env:TEMP 'EdgeTasks-demo-1228'
$exe = Join-Path $env:TEMP 'edge-run\EdgeTasks.exe'
$p = Start-Process -FilePath $exe -ArgumentList @('--data-dir', $demo) -PassThru
Start-Sleep 4
$panel = WaitWin 'EdgeTasksPanel' 6000
if($panel -eq [IntPtr]::Zero){ L 'NO_PANEL'; exit 1 }
L 'RESTARTED'
# 切到实验室
$lb=[U]::FindChild($panel,'ListBox')
[U]::Fore($panel); Start-Sleep -Milliseconds 500
[U]::ClickClient($panel,314,59); Start-Sleep -Milliseconds 800
[System.Windows.Forms.SendKeys]::SendWait('{DOWN}{DOWN}{ENTER}')
Start-Sleep -Milliseconds 900
Shot d5-restart
L 'STAGE5_RESTART_DONE'
