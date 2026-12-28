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
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [DllImport("user32.dll")] public static extern void keybd_event(byte vk,byte sc,uint f,IntPtr e);
 public delegate bool EW(IntPtr h,IntPtr l);
 public static IntPtr ByClass(string cls){IntPtr f=IntPtr.Zero;
  EnumWindows((h,l)=>{if(IsWindowVisible(h)){var cn=new StringBuilder(64);GetClassNameW(h,cn,64);
   if(cn.ToString()==cls){f=h;return false;}}return true;},IntPtr.Zero);return f;}
 public static void Fore(IntPtr h){keybd_event(0x12,0,0,IntPtr.Zero);keybd_event(0x12,0,2,IntPtr.Zero);ShowWindow(h,5);SetActiveWindow(h);SetForegroundWindow(h);}
}
"@
function Shot($name){$bmp=New-Object System.Drawing.Bitmap 1920,1080;$g=[System.Drawing.Graphics]::FromImage($bmp);$g.CopyFromScreen(0,0,0,0,$bmp.Size);$t=Join-Path $env:TEMP "c-$name.png";$bmp.Save($t);$g.Dispose();$bmp.Dispose();Copy-Item $t "\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\$name.png" -Force;Write-Output "SHOT $name"}
$panel=[U]::ByClass('EdgeTasksPanel')
if($panel -eq [IntPtr]::Zero){Write-Output 'NO_PANEL';exit}
# 直接 PostMessage WM_KEYDOWN/UP VK_ESCAPE 到面板窗口过程链
$VK=$panel
# 用真实键盘: 先确保前台
[U]::Fore($panel); Start-Sleep -Milliseconds 400
# 焦点可能在列表框, 用 SendKeys ESC
[System.Windows.Forms.SendKeys]::SendWait('{ESC}')
Start-Sleep -Milliseconds 1000
$strip=[U]::ByClass('EdgeTasksStrip')
$panelNow=[U]::ByClass('EdgeTasksPanel')
Write-Output ("STRIP_VISIBLE=" + ($strip -ne [IntPtr]::Zero) + " PANEL_VISIBLE=" + ($panelNow -ne [IntPtr]::Zero))
if($strip -ne [IntPtr]::Zero){Shot collapsed-strip}
# 点小条唤回
if($strip -ne [IntPtr]::Zero){
  Add-Type @"
using System;using System.Runtime.InteropServices;
public class M{[DllImport("user32.dll")]public static extern bool GetWindowRect(IntPtr h,out R r);
 [DllImport("user32.dll")]public static extern bool SetCursorPos(int x,int y);
 [DllImport("user32.dll")]public static extern void mouse_event(uint f,uint a,uint b,uint c,IntPtr d);
 public struct R{public int l,t,r,b;}}
"@
  $r=New-Object M+R; [M]::GetWindowRect($strip,[ref]$r)|Out-Null
  [M]::SetCursorPos(($r.l+$r.r)/2,($r.t+$r.b)/2); Start-Sleep -Milliseconds 200
  [M]::mouse_event(2,0,0,0,[IntPtr]0); [M]::mouse_event(4,0,0,0,[IntPtr]0)
  Start-Sleep -Milliseconds 1000
  Write-Output ("REEXPAND=" + ([U]::ByClass('EdgeTasksPanel') -ne [IntPtr]::Zero))
  Shot reexpanded
}
