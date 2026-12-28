Add-Type @"
using System;using System.Text;using System.Runtime.InteropServices;
public class U{
 [DllImport("user32.dll")] public static extern bool EnumWindows(EW cb,IntPtr l);
 [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr p,EW cb,IntPtr l);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
 [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h,out RECT rc);
 public delegate bool EW(IntPtr h,IntPtr l);
 public struct RECT{public int left,top,right,bottom;}
 public static IntPtr ByClass(string cls){IntPtr f=IntPtr.Zero;
  EnumWindows((h,l)=>{if(IsWindowVisible(h)){var cn=new StringBuilder(64);GetClassNameW(h,cn,64);
   if(cn.ToString()==cls){f=h;return false;}}return true;},IntPtr.Zero);return f;}
 public static string Cls(IntPtr h){var cn=new StringBuilder(64);GetClassNameW(h,cn,64);return cn.ToString();}
 public static IntPtr FindChild(IntPtr parent,string clsPart){IntPtr f=IntPtr.Zero;
  EnumChildWindows(parent,(h,l)=>{if(f==IntPtr.Zero&&IsWindowVisible(h)&&Cls(h).ToLower().Contains(clsPart.ToLower())){f=h;return false;}return true;},IntPtr.Zero);return f;}
}
"@
$panel=[U]::ByClass('EdgeTasksPanel')
$lb=[U]::FindChild($panel,'ListBox')
$count=[U]::SendMessage($lb,0x018B,[IntPtr]0,[IntPtr]0)  # LB_GETCOUNT
Write-Output ("panel="+$panel+" lb="+$lb+" count="+$count.ToInt64())
if($count.ToInt64() -gt 0){
  $rc=New-Object U+RECT
  $ptr=[Runtime.InteropServices.Marshal]::AllocHGlobal([Runtime.InteropServices.Marshal]::SizeOf($rc))
  [U]::SendMessage($lb,0x0197,[IntPtr]0,$ptr) | Out-Null  # LB_GETITEMRECT item0
  $r=[Runtime.InteropServices.Marshal]::PtrToStructure($ptr,[type]([U+RECT]))
  Write-Output ("item0 rect top="+$r.top+" bottom="+$r.bottom+" height="+($r.bottom-$r.top))
  $h=[U]::SendMessage($lb,0x0199,[IntPtr]0,[IntPtr]0)  # LB_GETITEMHEIGHT
  Write-Output ("item0 height="+$h.ToInt64())
  [Runtime.InteropServices.Marshal]::FreeHGlobal($ptr)
}
$pr=[U]::ByClass('EdgeTasksPanel')
$rr=[U]::GetWindowRect($pr)
$rc2=New-Object U+RECT
[System.Runtime.InteropServices.Marshal]::StructureToPtr($rc2,[IntPtr]0,[bool]0) 2>$null
Write-Output ("lb visible check done")
