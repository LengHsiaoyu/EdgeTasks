[Console]::OutputEncoding=[Text.Encoding]::UTF8
$ProgressPreference='SilentlyContinue'
$log = '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\smoke.log'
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
 [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h,uint m,IntPtr w,IntPtr l);
 public static void Click(IntPtr h){SendMessageW(h,0x00F5,IntPtr.Zero,IntPtr.Zero);}
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h,uint m,IntPtr w,string l);
 [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h,int id);
 public static void SetText(IntPtr dlg,int id,string t){SendMessageW(GetDlgItem(dlg,id),0x000C,IntPtr.Zero,t);}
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
 public static void Fore(IntPtr h){keybd_event(0x12,0,0,IntPtr.Zero);keybd_event(0x12,0,2,IntPtr.Zero);ShowWindow(h,5);SetActiveWindow(h);SetForegroundWindow(h);}
 public static void ClickPt(int x,int y){SetCursorPos(x,y);System.Threading.Thread.Sleep(200);mouse_event(2,0,0,0,IntPtr.Zero);mouse_event(4,0,0,0,IntPtr.Zero);}
 public static void ClickCenter(IntPtr h){RECT rc;GetWindowRect(h,out rc);ClickPt((rc.left+rc.right)/2,(rc.top+rc.bottom)/2);}
 public static void ClickClient(IntPtr h,double cx,double cy){double dpi=GetDpiForWindow(h);if(dpi==0)dpi=96;POINT p=new POINT();p.x=(int)(cx*dpi/96);p.y=(int)(cy*dpi/96);ClientToScreen(h,ref p);ClickPt(p.x,p.y);}
 public static RECT Rect(IntPtr h){RECT rc;GetWindowRect(h,out rc);return rc;}
}
"@
function WaitWin($cls,$ms){ $t0=Get-Date; while(((Get-Date)-$t0).TotalMilliseconds -lt $ms){
  $h=[U]::ByClass($cls); if($h -ne [IntPtr]::Zero){return $h}; Start-Sleep -Milliseconds 200 } return [IntPtr]::Zero }
function WaitGone($cls,$ms){ $t0=Get-Date; while(((Get-Date)-$t0).TotalMilliseconds -lt $ms){
  if([U]::ByClass($cls) -eq [IntPtr]::Zero){return $true}; Start-Sleep -Milliseconds 200 } return $false }
function Shot($name){$bmp=New-Object System.Drawing.Bitmap 1920,1080;$g=[System.Drawing.Graphics]::FromImage($bmp);$g.CopyFromScreen(0,0,0,0,$bmp.Size);$t=Join-Path $env:TEMP "w-$name.png";$bmp.Save($t);$g.Dispose();$bmp.Dispose();Copy-Item $t "\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\$name.png" -Force;L "SHOT $name"}

Get-Process EdgeTasks -EA SilentlyContinue | Stop-Process -Force
Start-Sleep 2
$demo = Join-Path $env:TEMP 'EdgeTasks-smoke-worker'
if (Test-Path $demo) { Remove-Item -Recurse -Force $demo }
New-Item -ItemType Directory -Force -Path $demo | Out-Null
$env:ET_DEBUG_LOG = Join-Path $demo 'worker.log'
$p = Start-Process -FilePath (Join-Path $env:TEMP 'edge-run\EdgeTasks.exe') -ArgumentList @('--data-dir', $demo) -PassThru
$panel = WaitWin 'EdgeTasksPanel' 6000
if($panel -eq [IntPtr]::Zero){ L 'FAIL no panel'; exit 1 }
L 'APP_UP (worker thread active)'
[U]::Fore($panel); Start-Sleep -Milliseconds 500

# 1) 表单保存 = submitWrite → worker → waitReq
[System.Windows.Forms.SendKeys]::SendWait('^n')
$f=WaitWin 'EdgeTasksForm' 3000
if($f -eq [IntPtr]::Zero){ L 'FAIL form-open'; exit 1 }
[U]::Fore($f); Start-Sleep -Milliseconds 500
[U]::SetText($f,501,"worker冒烟任务"); Start-Sleep -Milliseconds 300
$save=[U]::FindChild($f,'Button','保存')
if($save -eq [IntPtr]::Zero){ L 'FAIL save-btn'; exit 1 }
[U]::Click($save)
L ("FORM_CLOSED=" + (WaitGone 'EdgeTasksForm' 5000))
Start-Sleep -Milliseconds 500
Shot smoke-task

# 2) 勾选 = toggleRowAt → worker → drainResults
[U]::Fore($panel); Start-Sleep -Milliseconds 400
$lb=[U]::FindChild($panel,'ListBox','')
if($lb -eq [IntPtr]::Zero){L 'FAIL no listbox'; exit 1}
if($lb -eq [IntPtr]::Zero){L 'FAIL no listbox'; exit 1}
[U]::ClickClient($lb,331,28); Start-Sleep -Milliseconds 900
Shot smoke-checked

# 3) 收起 → 小条 → 点回
[System.Windows.Forms.SendKeys]::SendWait('{ESC}'); Start-Sleep -Milliseconds 900
$strip=WaitWin 'EdgeTasksStrip' 3000
L ("COLLAPSE_STRIP=" + ($strip -ne [IntPtr]::Zero))
if($strip -ne [IntPtr]::Zero){ [U]::ClickCenter($strip); Start-Sleep -Milliseconds 900; L ("REEXPAND=" + ([U]::ByClass('EdgeTasksPanel') -ne [IntPtr]::Zero)) }

# 4) 主菜单 → 完全退出 = doExit → drain → writePrefsDirect → close
[U]::Fore($panel); Start-Sleep -Milliseconds 300
[U]::ClickClient($panel,272,22)   # ⋯
Start-Sleep -Milliseconds 700
[System.Windows.Forms.SendKeys]::SendWait('{DOWN}{DOWN}{DOWN}{DOWN}{ENTER}')
Start-Sleep -Milliseconds 1500
$alive=[bool](Get-Process -Id $p.Id -EA SilentlyContinue)
if($alive){ L 'EXIT_VIA_MENU_FAILED (fallback kill)'; Stop-Process -Id $p.Id -Force; Start-Sleep 1 } else { L 'EXIT_CLEAN (drain+prefs flush path OK)' }
