[Console]::OutputEncoding=[Text.Encoding]::UTF8
$ProgressPreference='SilentlyContinue'
$log = '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\m2.log'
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
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h,uint m,IntPtr w,string l);
 [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h,int id);
 [DllImport("user32.dll")] public static extern IntPtr FindWindowW(IntPtr c,string n);
 public delegate bool EW(IntPtr h,IntPtr l);
 public struct POINT{public int x,y;}
 public struct RECT{public int left,top,right,bottom;}
 public static IntPtr ByClass(string cls){IntPtr f=IntPtr.Zero;
  EnumWindows((h,l)=>{if(IsWindowVisible(h)){var cn=new StringBuilder(64);GetClassNameW(h,cn,64);
   if(cn.ToString()==cls){f=h;return false;}}return true;},IntPtr.Zero);return f;}
 public static string Cls(IntPtr h){var cn=new StringBuilder(64);GetClassNameW(h,cn,64);return cn.ToString();}
 public static string Txt(IntPtr h){var sb=new StringBuilder(512);GetWindowTextW(h,sb,512);return sb.ToString();}
 public static IntPtr FindChild(IntPtr parent,string clsPart,string txtPart){IntPtr f=IntPtr.Zero;
  EnumChildWindows(parent,(h,l)=>{if(f==IntPtr.Zero&&IsWindowVisible(h)){
    string c=Cls(h).ToLower(); string t=Txt(h);
    if((string.IsNullOrEmpty(clsPart)||c.Contains(clsPart.ToLower()))&&(string.IsNullOrEmpty(txtPart)||t.Contains(txtPart))){f=h;return false;}}return true;},IntPtr.Zero);
  return f;}
 public static int LbCount(IntPtr lb){return (int)SendMessageW(lb,0x018B,IntPtr.Zero,IntPtr.Zero);}
 public static void Fore(IntPtr h){keybd_event(0x12,0,0,IntPtr.Zero);keybd_event(0x12,0,2,IntPtr.Zero);ShowWindow(h,5);SetActiveWindow(h);SetForegroundWindow(h);}
 public static void ClickPt(int x,int y){SetCursorPos(x,y);System.Threading.Thread.Sleep(200);mouse_event(2,0,0,0,IntPtr.Zero);mouse_event(4,0,0,0,IntPtr.Zero);}
 public static void RClickPt(int x,int y){SetCursorPos(x,y);System.Threading.Thread.Sleep(200);mouse_event(8,0,0,0,IntPtr.Zero);mouse_event(16,0,0,0,IntPtr.Zero);}
 public static void ClickCenter(IntPtr h){RECT rc;GetWindowRect(h,out rc);ClickPt((rc.left+rc.right)/2,(rc.top+rc.bottom)/2);}
 public static void ClickClient(IntPtr h,double cx,double cy){double dpi=GetDpiForWindow(h);if(dpi==0)dpi=96;POINT p=new POINT();p.x=(int)(cx*dpi/96);p.y=(int)(cy*dpi/96);ClientToScreen(h,ref p);ClickPt(p.x,p.y);}
 public static void SetText(IntPtr dlg,int id,string t){SendMessageW(GetDlgItem(dlg,id),0x000C,IntPtr.Zero,t);}
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern bool SetWindowTextW(IntPtr h,string t);
 public static void BMClick(IntPtr dlg,int id){SendMessageW(GetDlgItem(dlg,id),0x00F5,IntPtr.Zero,IntPtr.Zero);}
 public static RECT Rect(IntPtr h){RECT rc;GetWindowRect(h,out rc);return rc;}
}
"@
function WaitWin($cls,$ms){ $t0=Get-Date; while(((Get-Date)-$t0).TotalMilliseconds -lt $ms){
  $h=[U]::ByClass($cls); if($h -ne [IntPtr]::Zero){return $h}; Start-Sleep -Milliseconds 200 } return [IntPtr]::Zero }
function WaitGone($cls,$ms){ $t0=Get-Date; while(((Get-Date)-$t0).TotalMilliseconds -lt $ms){
  if([U]::ByClass($cls) -eq [IntPtr]::Zero){return $true}; Start-Sleep -Milliseconds 200 } return $false }
function Shot($name){$bmp=New-Object System.Drawing.Bitmap 1920,1080;$g=[System.Drawing.Graphics]::FromImage($bmp);$g.CopyFromScreen(0,0,0,0,$bmp.Size);$t=Join-Path $env:TEMP "w-$name.png";$bmp.Save($t);$g.Dispose();$bmp.Dispose();Copy-Item $t "\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\$name.png" -Force;L "SHOT $name"}
function NewTask($panel,$title){
  [U]::Fore($panel); Start-Sleep -Milliseconds 300
  $f=[IntPtr]::Zero
  for($try=0;$try -lt 3;$try++){
    [U]::Fore($panel); Start-Sleep -Milliseconds 500
    [System.Windows.Forms.SendKeys]::SendWait('^n')
    $f=WaitWin 'EdgeTasksForm' 2500
    if($f -ne [IntPtr]::Zero){break}
  }
  if($f -eq [IntPtr]::Zero){L "FAIL form $title"; return}
  [U]::SetText($f,501,$title); Start-Sleep -Milliseconds 200
  [U]::BMClick($f,505)
  if(-not (WaitGone 'EdgeTasksForm' 5000)){L "FAIL save $title"; Shot m2-savefail}
  Start-Sleep -Milliseconds 400
}

Get-Process EdgeTasks -EA SilentlyContinue | Stop-Process -Force
Start-Sleep 2
$demo = Join-Path $env:TEMP 'EdgeTasks-m2'
if (Test-Path $demo) { Remove-Item -Recurse -Force $demo }
New-Item -ItemType Directory -Force -Path $demo | Out-Null
$env:ET_DEBUG_LOG = Join-Path $demo 'worker.log'
$p = Start-Process -FilePath (Join-Path $env:TEMP 'edge-run\EdgeTasks.exe') -ArgumentList @('--data-dir', $demo) -PassThru
$panel = WaitWin 'EdgeTasksPanel' 6000
if($panel -eq [IntPtr]::Zero){ L 'FAIL no panel'; exit 1 }
L 'APP_UP'
Start-Sleep -Milliseconds 1200
$lb=[U]::FindChild($panel,'ListBox','')

# --- 建 3 个任务 ---
NewTask $panel "M2任务甲"
NewTask $panel "M2任务乙"
NewTask $panel "M2任务丙"
L ("ROWS=" + [U]::LbCount($lb))

# --- 撤销: 勾选第一条 -> Ctrl+Z ---
[U]::Fore($panel); Start-Sleep -Milliseconds 300
[U]::ClickClient($lb,331,28); Start-Sleep -Milliseconds 700
$cnt1=[U]::LbCount($lb)
[U]::Fore($panel); Start-Sleep -Milliseconds 200
[System.Windows.Forms.SendKeys]::SendWait('^z'); Start-Sleep -Milliseconds 800
$cnt2=[U]::LbCount($lb)
L ("UNDO: rows_after_done=$cnt1 rows_after_undo=$cnt2 (期望 2 3)")
Shot m2-undo

# --- 搜索: Ctrl+F 输入"乙" ---
[U]::Fore($panel); Start-Sleep -Milliseconds 200
[System.Windows.Forms.SendKeys]::SendWait('^f'); Start-Sleep -Milliseconds 400
$sb=[U]::FindChild($panel,'Edit','')
if($sb -eq [IntPtr]::Zero){ L 'FAIL searchbox' } else {
  L ("SB_OK=" + ($sb -ne [IntPtr]::Zero))
  [U]::ClickCenter($sb); Start-Sleep -Milliseconds 300
  [System.Windows.Forms.SendKeys]::SendWait("乙"); Start-Sleep -Milliseconds 700
  L ("SB_TEXT=[" + [U]::Txt($sb) + "]")
  L ("SEARCH rows=" + [U]::LbCount($lb) + " (期望 1)")
  Shot m2-search
  [System.Windows.Forms.SendKeys]::SendWait('{ESC}'); Start-Sleep -Milliseconds 600
  L ("SEARCH_CLEARED rows=" + [U]::LbCount($lb))
}

# --- Delete 键删除第 3 行 ---
[U]::Fore($panel); Start-Sleep -Milliseconds 300
[U]::ClickClient($lb,150,150); Start-Sleep -Milliseconds 300   # 选中第3行 (56DIP/行)
[System.Windows.Forms.SendKeys]::SendWait('{DEL}')
Start-Sleep -Milliseconds 900
L ("AFTER_DELETE rows=" + [U]::LbCount($lb) + " (期望 2)")

# --- 回收站: 更多 -> 回收站 ---
[U]::Fore($panel); Start-Sleep -Milliseconds 300
[U]::ClickClient($panel,273,22)   # ⋯ 主菜单
Start-Sleep -Milliseconds 700
[System.Windows.Forms.SendKeys]::SendWait('{DOWN}{DOWN}{DOWN}{DOWN}{ENTER}')  # 回收站…
$tr=WaitWin 'EdgeTasksTrash' 3000
if($tr -eq [IntPtr]::Zero){ L 'FAIL trash-dialog' } else {
  $tl=[U]::FindChild($tr,'ListBox','')
  L ("TRASH_ITEMS=" + [U]::LbCount($tl))
  Shot m2-trash
  [U]::BMClick($tr,1)   # 恢复
  Start-Sleep -Milliseconds 800
  L ("TRASH_AFTER_RESTORE=" + [U]::LbCount($tl) + " (期望 0)")
  [U]::BMClick($tr,3)   # 关闭
  Start-Sleep -Milliseconds 400
}
L ("RESTORED_ROWS=" + [U]::LbCount($lb) + " (期望 3)")

# --- 排序: 点排序标签 -> 优先级 ---
[U]::Fore($panel); Start-Sleep -Milliseconds 200
[U]::ClickClient($panel,320,104)   # 排序标签区
Start-Sleep -Milliseconds 600
[System.Windows.Forms.SendKeys]::SendWait('{DOWN}{DOWN}{ENTER}')  # 优先级
Start-Sleep -Milliseconds 700
Shot m2-sort
# --- 清单管理 ---
[U]::Fore($panel); Start-Sleep -Milliseconds 200
[U]::ClickClient($panel,273,22)
Start-Sleep -Milliseconds 600
[System.Windows.Forms.SendKeys]::SendWait('{DOWN}{DOWN}{DOWN}{DOWN}{DOWN}{ENTER}')  # 管理清单…
$mg=WaitWin 'EdgeTasksMgmt' 3000
if($mg -eq [IntPtr]::Zero){ [U]::Fore($panel); Start-Sleep -Milliseconds 400; [U]::ClickClient($panel,273,22); Start-Sleep -Milliseconds 700; [System.Windows.Forms.SendKeys]::SendWait('{DOWN}{DOWN}{DOWN}{DOWN}{DOWN}{ENTER}'); $mg=WaitWin 'EdgeTasksMgmt' 3000 }
if($mg -eq [IntPtr]::Zero){ L 'FAIL mgmt-dialog' } else {
  $ml=[U]::FindChild($mg,'ListBox','')
  L ("MGMT_ITEMS=" + [U]::LbCount($ml) + " (期望 1)")
  [U]::BMClick($mg,6)   # 新建
  Start-Sleep -Milliseconds 600
  $pf=WaitWin 'EdgeTasksPrompt' 2000
  if($pf -ne [IntPtr]::Zero){
    [U]::SetText($pf,601,'第二清单'); Start-Sleep -Milliseconds 200
    [U]::BMClick($pf,602)
    Start-Sleep -Milliseconds 800
  }
  L ("MGMT_AFTER_NEW=" + [U]::LbCount($ml) + " (期望 2)")
  Shot m2-mgmt
  [U]::BMClick($mg,7)   # 关闭
  Start-Sleep -Milliseconds 400
}
# --- Alt+↑ 微调 ---
[U]::Fore($panel); Start-Sleep -Milliseconds 200
[U]::ClickClient($lb,150,28); Start-Sleep -Milliseconds 200
[System.Windows.Forms.SendKeys]::SendWait('%{UP}'); Start-Sleep -Milliseconds 600
Shot m2-nudge
L 'M2_SMOKE_DONE'
