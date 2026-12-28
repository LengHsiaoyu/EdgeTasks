[Console]::OutputEncoding=[Text.Encoding]::UTF8
$ProgressPreference='SilentlyContinue'
$log = '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\m2b.log'
function L($m){ Write-Output $m; Add-Content -Path $log -Value ((Get-Date -f HH:mm:ss)+' '+$m) }
Set-Content -Path $log -Value '' -Encoding UTF8
Add-Type -AssemblyName System.Windows.Forms,System.Drawing
Add-Type @"
using System;using System.Text;using System.Runtime.InteropServices;
public class V{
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
 [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h,int id);
 public delegate bool EW(IntPtr h,IntPtr l);
 public struct POINT{public int x,y;}
 public struct RECT{public int left,top,right,bottom;}
 public static IntPtr ByClass(string cls){IntPtr f=IntPtr.Zero;
  EnumWindows((h,l)=>{if(IsWindowVisible(h)){var cn=new StringBuilder(64);GetClassNameW(h,cn,64);
   if(cn.ToString()==cls){f=h;return false;}}return true;},IntPtr.Zero);return f;}
 public static string Cls(IntPtr h){var cn=new StringBuilder(64);GetClassNameW(h,cn,64);return cn.ToString();}
 public static string Txt(IntPtr h){var sb=new StringBuilder(512);GetWindowTextW(h,sb,512);return sb.ToString();}
 public static IntPtr FindChild(IntPtr parent,string clsPart){IntPtr f=IntPtr.Zero;
  EnumChildWindows(parent,(h,l)=>{if(f==IntPtr.Zero&&IsWindowVisible(h)&&Cls(h).ToLower().Contains(clsPart.ToLower())){f=h;return false;}return true;},IntPtr.Zero);
  return f;}
 public static int LbCount(IntPtr lb){return (int)SendMessageW(lb,0x018B,IntPtr.Zero,IntPtr.Zero);}
 public static void Fore(IntPtr h){keybd_event(0x12,0,0,IntPtr.Zero);keybd_event(0x12,0,2,IntPtr.Zero);ShowWindow(h,5);SetActiveWindow(h);SetForegroundWindow(h);}
 public static void ClickPt(int x,int y){SetCursorPos(x,y);System.Threading.Thread.Sleep(200);mouse_event(2,0,0,0,IntPtr.Zero);mouse_event(4,0,0,0,IntPtr.Zero);}
 public static void ClickCenter(IntPtr h){RECT rc;GetWindowRect(h,out rc);ClickPt((rc.left+rc.right)/2,(rc.top+rc.bottom)/2);}
 public static void ClickClient(IntPtr h,double cx,double cy){double dpi=GetDpiForWindow(h);if(dpi==0)dpi=96;POINT p=new POINT();p.x=(int)(cx*dpi/96);p.y=(int)(cy*dpi/96);ClientToScreen(h,ref p);ClickPt(p.x,p.y);}
 public static void BMClick(IntPtr dlg,int id){SendMessageW(GetDlgItem(dlg,id),0x00F5,IntPtr.Zero,IntPtr.Zero);}
 [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h,uint m,IntPtr w,IntPtr l);
 public static void PMClick(IntPtr dlg,int id){PostMessageW(GetDlgItem(dlg,id),0x00F5,IntPtr.Zero,IntPtr.Zero);}
}
"@
function WaitWin($cls,$ms){ $t0=Get-Date; while(((Get-Date)-$t0).TotalMilliseconds -lt $ms){
  $h=[V]::ByClass($cls); if($h -ne [IntPtr]::Zero){return $h}; Start-Sleep -Milliseconds 200 } return [IntPtr]::Zero }
function WaitGone($cls,$ms){ $t0=Get-Date; while(((Get-Date)-$t0).TotalMilliseconds -lt $ms){
  if([V]::ByClass($cls) -eq [IntPtr]::Zero){return $true}; Start-Sleep -Milliseconds 200 } return $false }

# 复用上一轮数据目录 (3 任务在收件箱)
Get-Process EdgeTasks -EA SilentlyContinue | Stop-Process -Force
Start-Sleep 2
$demo = Join-Path $env:TEMP 'EdgeTasks-m2'
$env:ET_DEBUG_LOG = Join-Path $demo 'worker.log'
$p = Start-Process -FilePath (Join-Path $env:TEMP 'edge-run\EdgeTasks.exe') -ArgumentList @('--data-dir', $demo) -PassThru
$panel = WaitWin 'EdgeTasksPanel' 6000
if($panel -eq [IntPtr]::Zero){ L 'FAIL no panel'; exit 1 }
L 'APP_UP (persisted restart)'
Start-Sleep -Milliseconds 1000
$lb=[V]::FindChild($panel,'ListBox')
L ("ROWS=" + [V]::LbCount($lb) + " (期望 3, 重启持久)")

# --- 先切回手动排序: 点排序标签 -> 第一项 ---
[V]::Fore($panel); Start-Sleep -Milliseconds 400
[V]::ClickClient($panel,320,104); Start-Sleep -Milliseconds 700
[System.Windows.Forms.SendKeys]::SendWait('{DOWN}{ENTER}'); Start-Sleep -Milliseconds 700
# --- Alt+↑: 选中第2行上移 ---
[V]::Fore($panel); Start-Sleep -Milliseconds 400
[V]::ClickClient($lb,150,84); Start-Sleep -Milliseconds 300   # 第2行 (y=56+28)
[System.Windows.Forms.SendKeys]::SendWait('%{UP}'); Start-Sleep -Milliseconds 800
L 'NUDGED (DB 验证)'

# --- 管理清单 -> 新建 ---
[V]::Fore($panel); Start-Sleep -Milliseconds 300
[V]::ClickClient($panel,273,22)   # ⋯
Start-Sleep -Milliseconds 700
[System.Windows.Forms.SendKeys]::SendWait('{DOWN}{DOWN}{DOWN}{DOWN}{DOWN}{ENTER}')  # 管理清单…
$mg=WaitWin 'EdgeTasksMgmt' 3000
if($mg -eq [IntPtr]::Zero){ L 'FAIL mgmt'; exit 1 }
L 'MGMT_OPEN'
[V]::PMClick($mg,6)   # 新建清单 (异步, 防阻塞)
$pf=WaitWin 'EdgeTasksPrompt' 3000
if($pf -eq [IntPtr]::Zero){ L 'FAIL prompt'; exit 1 }
L 'PROMPT_OPEN'
# 用剪贴板粘贴中文名 (SendKeys unicode 直打)
[System.Windows.Forms.Clipboard]::SetText('运动清单')
[V]::Fore($pf); Start-Sleep -Milliseconds 300
[V]::ClickCenter([V]::FindChild($pf,'Edit'))
Start-Sleep -Milliseconds 200
[System.Windows.Forms.SendKeys]::SendWait('^v'); Start-Sleep -Milliseconds 300
# 点确定 (IDC_PROMPT_OK=602)
[V]::PMClick($pf,602)
Start-Sleep -Milliseconds 900
L ("PROMPT_CLOSED=" + (WaitGone 'EdgeTasksPrompt' 4000))
$ml=[V]::FindChild($mg,'ListBox')
L ("MGMT_ITEMS=" + [V]::LbCount($ml) + " (期望 2)")
[V]::BMClick($mg,7)   # 关闭 (最后同步无妨)
WaitGone 'EdgeTasksMgmt' 4000 | Out-Null
L 'DONE'
