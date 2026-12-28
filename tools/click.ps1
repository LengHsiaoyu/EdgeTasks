[Console]::OutputEncoding=[Text.Encoding]::UTF8
Add-Type @"
using System;using System.Runtime.InteropServices;
public class M{
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);
 [DllImport("user32.dll")] public static extern void mouse_event(uint f,uint dx,uint dy,uint d,IntPtr e);
 public const uint DOWN=2, UP=4;
 public static void Click(int x,int y){ SetCursorPos(x,y); System.Threading.Thread.Sleep(150);
  mouse_event(DOWN,0,0,0,IntPtr.Zero); mouse_event(UP,0,0,0,IntPtr.Zero); }
}
"@
# 保存按钮全屏坐标
[M]::Click(1833,382)
Start-Sleep 2
Write-Output "CLICKED"
