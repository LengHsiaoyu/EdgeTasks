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
 [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr p,EW cb,IntPtr l);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
 [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h,int n);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h,StringBuilder s,int n);
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h,out RECT rc);
 [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h,ref POINT p);
 [DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);
 [DllImport("user32.dll")] public static extern void mouse_event(uint f,uint dx,uint dy,uint d,IntPtr e);
 [DllImport("user32.dll")] public static extern void keybd_event(byte vk,byte sc,uint f,IntPtr e);
 [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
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
 public static IntPtr FirstByCls(IntPtr parent,string clsPart){return FindChild(parent,clsPart,null);}
 public static System.Collections.Generic.List<System.IntPtr> Edits(IntPtr parent){
  var r=new System.Collections.Generic.List<System.IntPtr>();
  EnumChildWindows(parent,(h,l)=>{if(Cls(h)=="Edit") r.Add(h);return true;},IntPtr.Zero);return r;}
 public static void Fore(IntPtr h){keybd_event(0x12,0,0,IntPtr.Zero);keybd_event(0x12,0,2,IntPtr.Zero);
  ShowWindow(h,5); SetForegroundWindow(h);}
 public static void ClickPt(int x,int y){SetCursorPos(x,y);System.Threading.Thread.Sleep(180);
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
if($panel -eq [IntPtr]::Zero){ L 'NO_PANEL'; exit 1 }
$listBox=[U]::FirstByCls($panel,'Edit')  # placeholder, fix below
$listBox=[U]::FindChild($panel,'ListBox',$null)
L ("LISTBOX=" + $listBox + " cls=" + [U]::Cls($listBox))

# --- 切到实验室 ---
[U]::Fore($panel); Start-Sleep -Milliseconds 500
[U]::ClickClient($panel,314,59)
Start-Sleep -Milliseconds 800
[System.Windows.Forms.SendKeys]::SendWait('{DOWN}{DOWN}{ENTER}')
Start-Sleep -Milliseconds 900
L 'SWITCHED 实验室'
Shot s2-lab

function Fill-Form($form,$title,$due,$priIndex){
  [U]::Fore($form); Start-Sleep -Milliseconds 400
  $edits=[U]::Edits($form)
  L ("  edits=" + $edits.Count)
  if($edits.Count -ge 1){ [U]::ClickCenter($edits[0]); Start-Sleep -Milliseconds 250
    [System.Windows.Forms.SendKeys]::SendWait("^a{DEL}$title"); Start-Sleep -Milliseconds 350 }
  if($due -and $edits.Count -ge 2){ [U]::ClickCenter($edits[1]); Start-Sleep -Milliseconds 250
    [System.Windows.Forms.SendKeys]::SendWait("^a{DEL}$due"); Start-Sleep -Milliseconds 350 }
  if($priIndex -ne $null){
    $combo=[U]::FirstByCls($form,'ComboBox')
    if($combo -ne [IntPtr]::Zero){
      [U]::ClickCenter($combo); Start-Sleep -Milliseconds 400
      for($i=0;$i -lt $priIndex;$i++){ [System.Windows.Forms.SendKeys]::SendWait('{DOWN}') }
      [System.Windows.Forms.SendKeys]::SendWait('{ENTER}'); Start-Sleep -Milliseconds 300 }
  }
}
function Click-Button($form,$text){
  $b=[U]::FindChild($form,'Button',$text)
  if($b -ne [IntPtr]::Zero){ [U]::ClickCenter($b); return $true }
  return $false
}

# --- 提交实验报告 ---
[System.Windows.Forms.SendKeys]::SendWait('^n')
$f=WaitWin 'EdgeTasksForm' 3000
if($f -eq [IntPtr]::Zero){ L 'FORM_FAIL report'; exit 1 }
Fill-Form $f '提交实验报告' '今天 18:00' 1
Click-Button $f '保存' | Out-Null
if(WaitGone 'EdgeTasksForm' 4000){ L 'TASK report OK' } else { L 'TASK report STILL'; Shot s2x }
Start-Sleep -Milliseconds 500
Shot s3-report

function Add-Step($title){
  [U]::ClickClient($listBox,150,28); Start-Sleep -Milliseconds 400
  [U]::Fore($panel); Start-Sleep -Milliseconds 300
  [System.Windows.Forms.SendKeys]::SendWait('{ENTER}')
  $ef=WaitWin 'EdgeTasksForm' 3000
  if($ef -eq [IntPtr]::Zero){ L "EDITFORM_FAIL $title"; return }
  [U]::Fore($ef); Start-Sleep -Milliseconds 300
  if(-not (Click-Button $ef '添加子任务')){
    L "NOSTEPBTN $title"
    $c=[U]::FindChild($ef,'Button','取消'); if($c -ne [IntPtr]::Zero){[U]::ClickCenter($c)}
    WaitGone 'EdgeTasksForm' 2000|Out-Null; return }
  $sf=WaitWin 'EdgeTasksForm' 3000
  if($sf -eq [IntPtr]::Zero){ L "STEPFORM_FAIL $title"; return }
  Fill-Form $sf $title $null $null
  Click-Button $sf '保存' | Out-Null
  WaitGone 'EdgeTasksForm' 4000 | Out-Null
  Start-Sleep -Milliseconds 400
  L "STEP $title OK"
}
Add-Step '整理实验数据'
Add-Step '补齐结论和图注'

[U]::Fore($panel); Start-Sleep -Milliseconds 300
[System.Windows.Forms.SendKeys]::SendWait('^n')
$f2=WaitWin 'EdgeTasksForm' 3000
if($f2 -ne [IntPtr]::Zero){ Fill-Form $f2 '准备组会幻灯片' $null $null; Click-Button $f2 '保存'|Out-Null; WaitGone 'EdgeTasksForm' 4000|Out-Null; L 'TASK 组会 OK' }
Start-Sleep -Milliseconds 600
Shot s4-tasks

[U]::ClickClient($listBox,331,71); Start-Sleep -Milliseconds 800
L 'CHECKED step1'
Shot s5-halfdone

[U]::Fore($panel); Start-Sleep -Milliseconds 300
[U]::ClickClient($panel,300,22)
Start-Sleep -Milliseconds 1000
Shot s6-strip
L 'STAGE2_END'
