[Console]::OutputEncoding=[Text.Encoding]::UTF8
Add-Type @"
using System;using System.Text;using System.Runtime.InteropServices;
public class D{
 [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h,EnumProc cb,IntPtr l);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h,StringBuilder s,int n);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
 public delegate bool EnumProc(IntPtr h,IntPtr l);
 public static string Run(IntPtr dlg){
  var o=new StringBuilder();
  EnumChildWindows(dlg,(h,l)=>{var t=new StringBuilder(512);GetWindowTextW(h,t,512);
   var c=new StringBuilder(64);GetClassNameW(h,c,64);
   o.Append(c.ToString()).Append("=[").Append(t.ToString()).Append("] ");return true;},IntPtr.Zero);
  return o.ToString();
 }
}
public class E{
 [DllImport("user32.dll")] public static extern bool EnumWindows(D2 cb,IntPtr l);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
 public delegate bool D2(IntPtr h,IntPtr l);
 public static IntPtr Find(){IntPtr found=IntPtr.Zero;
  EnumWindows((h,l)=>{uint pid;GetWindowThreadProcessId(h,out pid);
   var cn=new StringBuilder(64);GetClassNameW(h,cn,64);
   if(cn.ToString()=="#32770"){found=h;return false;}return true;},IntPtr.Zero);
  return found;}
}
"@
$dlg=[E]::Find()
$out = if($dlg -ne [IntPtr]::Zero){ [D]::Run($dlg) } else { "NO_DIALOG" }
[System.IO.File]::WriteAllText('\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\errdlg.txt', $out, [Text.Encoding]::UTF8)
