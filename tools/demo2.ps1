[Console]::OutputEncoding=[Text.Encoding]::UTF8
$ProgressPreference='SilentlyContinue'
$log = '\\wsl.localhost\Ubuntu\home\lxy\code\TaskTool\EdgeTasks\out\demo2.log'
function L($m){ Write-Output $m; Add-Content -Path $log -Value ((Get-Date -f HH:mm:ss)+' '+$m) }
Set-Content -Path $log -Value '' -Encoding UTF8
Add-Type -AssemblyName System.Windows.Forms,System.Drawing
Add-Type @"
using System;using System.Text;using System.Runtime.InteropServices;
public class U{
 [DllImport("user32.dll")] public static extern bool EnumWindows(EW cb,IntPtr l);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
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
 public static void Fore(IntPtr h){keybd_event(0x12,0,0,IntPtr.Zero);keybd_event(0x12,0,2,IntPtr.Zero);
  ShowWindow(h,5); SetForegroundWindow(h);}
 public static void ClickPt(int x,int y){SetCursorPos(x,y);System.Threading.Thread.Sleep(200);
  mouse_event(2,0,0,0,IntPtr.Zero);mouse_event(4,0,0,0,IntPtr.Zero);}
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
if($panel -eq [IntPtr]::Zero){ L 'NO_PANEL'; exit 1 }
$listBox=[IntPtr]::Zero
Add-Type @"
using System;using System.Text;using System.Runtime.InteropServices;
public class C{
 [DllImport("user32.dll")] public static extern IntPtr FindWindowEx(IntPtr p,IntPtr c,string cls,string t);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
 public static IntPtr FirstListBox(IntPtr parent){
  for(IntPtr h=FindWindowEx(parent,IntPtr.Zero,null,null); h!=IntPtr.Zero; h=FindWindowEx(parent,h,null,null)){
   var cn=new StringBuilder(64);GetClassNameW(h,cn,64);
   if(cn.ToString()=="LISTBOX") return h;}
  return IntPtr.Zero;}
}
"@
$listBox=[C]::FirstListBox($panel)
L ("LISTBOX=" + $listBox)

# --- 切到实验室: 点 … 再键盘 下下回车 (收件箱,实验室) ---
[U]::Fore($panel); Start-Sleep -Milliseconds 500
[U]::ClickClient($panel,314,59)   # … 溢出入口
Start-Sleep -Milliseconds 700
[System.Windows.Forms.SendKeys]::SendWait('{DOWN}{DOWN}{ENTER}')
Start-Sleep -Milliseconds 800
L 'SWITCHED 实验室'
Shot s2-lab

# --- 新建任务: 提交实验报告 ---
[U]::Fore($panel); Start-Sleep -Milliseconds 400
[System.Windows.Forms.SendKeys]::SendWait('^n')
$form=WaitWin 'EdgeTasksForm' 3000
if($form -eq [IntPtr]::Zero){ L 'FORM_FAIL report'; exit 1 }
[U]::Fore($form); Start-Sleep -Milliseconds 400
[U]::ClickClient($form,180,44)    # 标题编辑
[System.Windows.Forms.SendKeys]::SendWait('提交实验报告')
Start-Sleep -Milliseconds 400
[U]::ClickClient($form,106,94)    # 期限编辑
[System.Windows.Forms.SendKeys]::SendWait('今天 18:00')
Start-Sleep -Milliseconds 400
[U]::ClickClient($form,274,94)    # 优先级下拉(打开)
Start-Sleep -Milliseconds 500
[System.Windows.Forms.SendKeys]::SendWait('{DOWN}{ENTER}')  # 普通->高优先级
Start-Sleep -Milliseconds 400
[U]::ClickClient($form,306,299)   # 保存 (HH=330)
if(-not (WaitGone 'EdgeTasksForm' 4000)){ L 'FORM_STILL report'; Shot s2x-reportfail }
else { L 'TASK report OK' }

# --- 两个步骤: 双击第一行打开编辑 -> 添加子任务 ---
function Add-Step($title){
  $lb=[C]::FirstListBox($panel)
  [U]::ClickClient($lb,150,28)      # 选中根任务行
  Start-Sleep -Milliseconds 400
  [U]::Fore($panel); Start-Sleep -Milliseconds 300
  [System.Windows.Forms.SendKeys]::SendWait('{ENTER}')  # 打开编辑表单
  $f=WaitWin 'EdgeTasksForm' 3000
  if($f -eq [IntPtr]::Zero){ L "EDITFORM_FAIL $title"; return }
  [U]::Fore($f); Start-Sleep -Milliseconds 400
  [U]::ClickClient($f,79,299)       # ＋添加子任务 (编辑根 HH=330)
  $sf=WaitWin 'EdgeTasksForm' 3000
  if($sf -eq [IntPtr]::Zero){ L "STEPFORM_FAIL $title"; return }
  [U]::Fore($sf); Start-Sleep -Milliseconds 400
  [U]::ClickClient($sf,180,44)
  [System.Windows.Forms.SendKeys]::SendWait($title)
  Start-Sleep -Milliseconds 400
  [U]::ClickClient($sf,306,269)     # 保存 (步骤表单 HH=300)
  WaitGone 'EdgeTasksForm' 4000 | Out-Null
  Start-Sleep -Milliseconds 400
  L "STEP $title OK"
}
Add-Step '整理实验数据'
Add-Step '补齐结论和图注'

# --- 第二个主任务: 准备组会幻灯片 ---
[U]::Fore($panel); Start-Sleep -Milliseconds 400
[System.Windows.Forms.SendKeys]::SendWait('^n')
$f2=WaitWin 'EdgeTasksForm' 3000
if($f2 -ne [IntPtr]::Zero){
  [U]::Fore($f2); Start-Sleep -Milliseconds 400
  [U]::ClickClient($f2,180,44)
  [System.Windows.Forms.SendKeys]::SendWait('准备组会幻灯片')
  Start-Sleep -Milliseconds 400
  [U]::ClickClient($f2,306,299)
  WaitGone 'EdgeTasksForm' 4000 | Out-Null
  L 'TASK 组会 OK'
}
Start-Sleep -Milliseconds 600
Shot s3-tasks

# --- 勾选第一步 (行: 根0-56, 步骤1 56-86) ---
$lb=[C]::FirstListBox($panel)
[U]::ClickClient($lb,331,71)
Start-Sleep -Milliseconds 800
L 'CHECKED step1'
Shot s4-halfdone

# --- 收起 -> 小条 ---
[U]::Fore($panel); Start-Sleep -Milliseconds 300
[U]::ClickClient($panel,300,22)    # — 收起
Start-Sleep -Milliseconds 900
Shot s5-strip
L 'STAGE2_END'
