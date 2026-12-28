[Console]::OutputEncoding=[Text.Encoding]::UTF8
$ProgressPreference='SilentlyContinue'
$log = '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\demo6.log'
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
 public static void ClickPt(int x,int y){SetCursorPos(x,y);System.Threading.Thread.Sleep(220);
  mouse_event(2,0,0,0,IntPtr.Zero);mouse_event(4,0,0,0,IntPtr.Zero);}
 public static void ClickClient(IntPtr h,double cx,double cy){
  double dpi=GetDpiForWindow(h); if(dpi==0)dpi=96;
  POINT p=new POINT();p.x=(int)(cx*dpi/96);p.y=(int)(cy*dpi/96);ClientToScreen(h,ref p);ClickPt(p.x,p.y);}
 public static RECT Rect(IntPtr h){RECT rc;GetWindowRect(h,out rc);return rc;}
}
"@
function Shot($name){
  $bmp = New-Object System.Drawing.Bitmap 1920,1080
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen(0,0,0,0,$bmp.Size)
  $tmp = Join-Path $env:TEMP ("shot-$name.png")
  $bmp.Save($tmp); $g.Dispose(); $bmp.Dispose()
  Copy-Item $tmp "\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\$name.png" -Force
  L "SHOT $name"
}
$panel=[U]::ByClass('EdgeTasksPanel')
if($panel -eq [IntPtr]::Zero){ L 'NO_PANEL'; exit 1 }
$pr=[U]::Rect($panel)
L ("panel rect "+$pr.left+","+$pr.top+" "+($pr.right-$pr.left)+"x"+($pr.bottom-$pr.top))
[U]::Fore($panel); Start-Sleep -Milliseconds 500

# --- 展开"已完成 1"看完成区 (底部左侧, client y≈520-28) ---
[U]::ClickClient($panel,60,492); Start-Sleep -Milliseconds 700
Shot d6-done-section
# 收起完成区
[U]::ClickClient($panel,60,492); Start-Sleep -Milliseconds 500

# --- 点最小化 — 收起成小条 ---
[U]::Fore($panel); Start-Sleep -Milliseconds 400
[U]::ClickClient($panel,302,22); Start-Sleep -Milliseconds 1100
$strip=[U]::ByClass('EdgeTasksStrip')
$panelVis=[U]::ByClass('EdgeTasksPanel')
L ("STRIP=" + $strip + " PANEL_STILL_VISIBLE=" + ($panelVis -ne [IntPtr]::Zero))
if($strip -ne [IntPtr]::Zero){
  $sr=[U]::Rect($strip); L ("strip rect "+$sr.left+","+$sr.top+" "+($sr.right-$sr.left)+"x"+($sr.bottom-$sr.top))
}
Shot d6-strip

# --- 点小条唤回面板 ---
if($strip -ne [IntPtr]::Zero){
  [U]::ClickPt(($sr.left+$sr.right)/2,($sr.top+$sr.bottom)/2); Start-Sleep -Milliseconds 900
  L ("REEXPAND panel=" + ([U]::ByClass('EdgeTasksPanel') -ne [IntPtr]::Zero))
  Shot d6-reexpand
}
L 'STAGE6_END'
