[Console]::OutputEncoding=[Text.Encoding]::UTF8
Add-Type -AssemblyName System.Windows.Forms,System.Drawing
Add-Type @"
using System;using System.Text;using System.Runtime.InteropServices;
public class U{
 [DllImport("user32.dll")] public static extern bool EnumWindows(EW cb,IntPtr l);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern IntPtr SetActiveWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h,int n);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h,ref POINT p);
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);
 [DllImport("user32.dll")] public static extern void mouse_event(uint f,uint dx,uint dy,uint d,IntPtr e);
 [DllImport("user32.dll")] public static extern void keybd_event(byte vk,byte sc,uint f,IntPtr e);
 [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
 public delegate bool EW(IntPtr h,IntPtr l);
 public struct POINT{public int x,y;}
 public static IntPtr ByClass(string cls){IntPtr f=IntPtr.Zero;
  EnumWindows((h,l)=>{if(IsWindowVisible(h)){var cn=new StringBuilder(64);GetClassNameW(h,cn,64);
   if(cn.ToString()==cls){f=h;return false;}}return true;},IntPtr.Zero);return f;}
 public static void Fore(IntPtr h){keybd_event(0x12,0,0,IntPtr.Zero);keybd_event(0x12,0,2,IntPtr.Zero);ShowWindow(h,5);SetActiveWindow(h);SetForegroundWindow(h);}
 public static void ClickPt(int x,int y){SetCursorPos(x,y);System.Threading.Thread.Sleep(220);mouse_event(2,0,0,0,IntPtr.Zero);mouse_event(4,0,0,0,IntPtr.Zero);}
 public static void ClickClient(IntPtr h,double cx,double cy){double dpi=GetDpiForWindow(h);if(dpi==0)dpi=96;POINT p=new POINT();p.x=(int)(cx*dpi/96);p.y=(int)(cy*dpi/96);ClientToScreen(h,ref p);ClickPt(p.x,p.y);}
}
"@
function Shot($name){$bmp=New-Object System.Drawing.Bitmap 1920,1080;$g=[System.Drawing.Graphics]::FromImage($bmp);$g.CopyFromScreen(0,0,0,0,$bmp.Size);$t=Join-Path $env:TEMP "s-$name.png";$bmp.Save($t);$g.Dispose();$bmp.Dispose();Copy-Item $t "\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\$name.png" -Force;Write-Output "SHOT $name"}
$panel=[U]::ByClass('EdgeTasksPanel')
if($panel -eq [IntPtr]::Zero){Write-Output 'NO_PANEL';exit}
[U]::Fore($panel);Start-Sleep -Milliseconds 500
# 切实验室
[U]::ClickClient($panel,314,59);Start-Sleep -Milliseconds 700
[System.Windows.Forms.SendKeys]::SendWait('{DOWN}{DOWN}{ENTER}')
Start-Sleep -Milliseconds 800
Shot fix-lab
# 收起成小条
[U]::Fore($panel);Start-Sleep -Milliseconds 300
[U]::ClickClient($panel,302,22);Start-Sleep -Milliseconds 1000
$strip=[U]::ByClass('EdgeTasksStrip')
Write-Output ("STRIP=" + ($strip -ne [IntPtr]::Zero) + " PANEL=" + ([U]::ByClass('EdgeTasksPanel') -ne [IntPtr]::Zero))
if($strip -ne [IntPtr]::Zero){Shot fix-strip}
