Add-Type @"
using System;using System.Text;using System.Runtime.InteropServices;
public class K{
 [DllImport("user32.dll")] public static extern bool EnumWindows(EW cb,IntPtr l);
 [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr p,EW cb,IntPtr l);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
 public delegate bool EW(IntPtr h,IntPtr l);
 public static IntPtr Panel(){IntPtr f=IntPtr.Zero;
  EnumWindows((h,l)=>{if(IsWindowVisible(h)){var cn=new StringBuilder(64);GetClassNameW(h,cn,64);
   if(cn.ToString()=="EdgeTasksPanel"){f=h;return false;}}return true;},IntPtr.Zero);return f;}
 public static void Kids(IntPtr p){
  EnumChildWindows(p,(h,l)=>{var cn=new StringBuilder(64);GetClassNameW(h,cn,64);
   Console.WriteLine("child "+h+" cls="+cn.ToString()+" vis="+IsWindowVisible(h));return true;},IntPtr.Zero);}
}
"@
$pn=[K]::Panel()
[Console]::WriteLine("panel="+$pn)
[K]::Kids($pn)
