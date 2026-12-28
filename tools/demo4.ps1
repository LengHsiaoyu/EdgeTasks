[Console]::OutputEncoding=[Text.Encoding]::UTF8
$ProgressPreference='SilentlyContinue'
$log = '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\demo4.log'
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
 [DllImport("user32.dll")] public static extern IntPtr GetFocus();
 public delegate bool EW(IntPtr h,IntPtr l);
 public struct POINT{public int x,y;}
 public struct RECT{public int left,top,right,bottom;}
 public static IntPtr ByClass(string cls){IntPtr f=IntPtr.Zero;
  EnumWindows((h,l)=>{if(IsWindowVisible(h)){var cn=new StringBuilder(64);GetClassNameW(h,cn,64);
   if(cn.ToString()==cls){f=h;return false;}}return true;},IntPtr.Zero);return f;}
 public static string Cls(IntPtr h){var cn=new StringBuilder(64);GetClassNameW(h,cn,64);return cn.ToString();}
 public static string Txt(IntPtr h){var sb=new StringBuilder(256);GetWindowTextW(h,sb,256);return sb.ToString();}
 public static IntPtr FindChild(IntPtr parent,string clsPart,string txtPart){IntPtr f=IntPtr.Zero;
  EnumChildWindows(parent,(h,l)=>{if(f==IntPtr.Zero&&IsWindowVisible(h)){
    string c=Cls(h).ToLower(); string t=Txt(h);
    if((clsPart==null||c.Contains(clsPart.ToLower()))&&(txtPart==null||t.Contains(txtPart))){f=h;return false;}}return true;},IntPtr.Zero);
  return f;}
 public static System.Collections.Generic.List<System.IntPtr> Edits(IntPtr parent){
  var r=new System.Collections.Generic.List<System.IntPtr>();
  EnumChildWindows(parent,(h,l)=>{if(Cls(h)=="Edit") r.Add(h);return true;},IntPtr.Zero);return r;}
 public static void Fore(IntPtr h){keybd_event(0x12,0,0,IntPtr.Zero);keybd_event(0x12,0,2,IntPtr.Zero);
  ShowWindow(h,5); SetActiveWindow(h); SetForegroundWindow(h);}
 public static void ClickPt(int x,int y){SetCursorPos(x,y);System.Threading.Thread.Sleep(200);
  mouse_event(2,0,0,0,IntPtr.Zero);mouse_event(4,0,0,0,IntPtr.Zero);}
 public static void ClickCenter(IntPtr h){RECT rc;GetWindowRect(h,out rc);ClickPt((rc.left+rc.right)/2,(rc.top+rc.bottom)/2);}
 public static void ClickClient(IntPtr h,double cx,double cy){
  double dpi=GetDpiForWindow(h); if(dpi==0)dpi=96;
  POINT p=new POINT();p.x=(int)(cx*dpi/96);p.y=(int)(cy*dpi/96);ClientToScreen(h,ref p);ClickPt(p.x,p.y);}
}
"@
function WaitWin($cls,$ms){ $t0=Get-Date; while(((Get-Date)-$t0).TotalMilliseconds -lt $ms){
  $h=[U]::ByClass($cls); if($h -ne [IntPtr]::Zero){return $h}; Start-Sleep -Milliseconds 200 } return [IntPtr]::Zero }
function WaitGone($cls,$ms){ $t0=Get-Date; while(((Get-Date)-$t0).TotalMilliseconds -lt $ms){
  if([U]::ByClass($cls) -eq [IntPtr]::Zero){return $true}; Start-Sleep -Milliseconds 200 } return $false }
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
$lb=[U]::FindChild($panel,'ListBox',$null)
# 当前打开的 添加子任务 表单
$f=[U]::ByClass('EdgeTasksForm')
if($f -ne [IntPtr]::Zero){
  L ("FORM_OPEN title=[" + [U]::Txt($f) + "]")
  $edits=[U]::Edits($f)
  [U]::Fore($f); Start-Sleep -Milliseconds 500
  [U]::ClickCenter($edits[0]); Start-Sleep -Milliseconds 400
  [System.Windows.Forms.SendKeys]::SendWait("^a{DEL}")
  Start-Sleep -Milliseconds 200
  [System.Windows.Forms.SendKeys]::SendWait("补齐结论和图注")
  Start-Sleep -Milliseconds 600
  # 校验标题已入
  $now=[U]::Txt($edits[0]); L ("  title_now=[" + $now + "]")
  $b=[U]::FindChild($f,'Button','保存'); [U]::ClickCenter($b)
  if(WaitGone 'EdgeTasksForm' 4000){ L 'STEP2 saved' } else { L 'STEP2 STILL_OPEN'; Shot d4-stuck }
} else { L 'NO_OPEN_FORM' }
Start-Sleep -Milliseconds 600
Shot d4-steps

# --- 勾选 step1 (整理实验数据, 行1 y~71, x~331) ---
[U]::Fore($panel); Start-Sleep -Milliseconds 400
[U]::ClickClient($lb,331,71); Start-Sleep -Milliseconds 900
Shot d4-check
L 'STAGE4_END'
