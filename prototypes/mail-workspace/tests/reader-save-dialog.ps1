param([int]$OwnerPid,[string]$MenuLabel,[string]$Destination,[string]$SuggestedName,[switch]$DialogOnly)
# Exercise Save As in the one WebView2 workspace launched by the regression.
$ErrorActionPreference='Stop'
if (Test-Path -LiteralPath $Destination) { throw 'Expected a fresh attachment destination' }
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
Add-Type -AssemblyName Accessibility
$ui=[Windows.Automation.AutomationElement]
$scope=[Windows.Automation.TreeScope]
$type=[Windows.Automation.ControlType]
# TrackPopupMenuEx is a Win32 menu, not an element of the shell WebView.
Add-Type -ReferencedAssemblies ([Accessibility.IAccessible].Assembly.Location) -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
using System.Collections.Generic;
public static class ReaderMenu {
    [DllImport("oleacc.dll")] static extern int AccessibleObjectFromWindow(IntPtr h,uint objectId,ref Guid iid,[MarshalAs(UnmanagedType.Interface)] out Accessibility.IAccessible accessible);
    public static string AccessibilityState="";
    public static bool AccessibleAction(IntPtr popup,string expected) {
        // A standard Win32 menu may expose only a Pane through UIA. Its MSAA
        // client, when available, can invoke the specific menu item without
        // moving the pointer or taking input from the foreground application.
        Guid iid=typeof(Accessibility.IAccessible).GUID;Accessibility.IAccessible a;
        int hr=AccessibleObjectFromWindow(popup,0xfffffffc,ref iid,out a);
        if(hr!=0 || a==null){AccessibilityState="no MSAA client";return false;}
        try {
            int n=a.accChildCount;
            AccessibilityState="role="+Convert.ToInt32(a.get_accRole(0))+"; children="+n;
            if(n!=2)return false;
            for(int i=1;i<=n;i++){
                object id=i;
                if(Convert.ToInt32(a.get_accRole(id))!=0x0c || a.get_accName(id)!=expected ||
                   (Convert.ToInt32(a.get_accState(id)) & (1|0x8000))!=0)continue;
                a.accDoDefaultAction(id);
                Stage="MSAA menu item";return true;
            }
            return false;
        } catch(COMException e) {AccessibilityState+="; HRESULT="+e.ErrorCode;return false;}
        finally{Marshal.ReleaseComObject(a);}
    }
    delegate bool Each(IntPtr hwnd, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumWindows(Each cb, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr h,Each cb,IntPtr data);
    [DllImport("user32.dll")] static extern int GetDlgCtrlID(IntPtr h);
    [DllImport("user32.dll")] static extern IntPtr GetDlgItem(IntPtr h,int id);
    [DllImport("user32.dll")] static extern IntPtr GetParent(IntPtr h);
    [DllImport("user32.dll",EntryPoint="SendMessageTimeoutW",CharSet=CharSet.Unicode)] static extern IntPtr ReadText(IntPtr h,uint m,IntPtr w,StringBuilder text,uint flags,uint ms,out IntPtr result);
    [DllImport("user32.dll",EntryPoint="SendMessageTimeoutW",CharSet=CharSet.Unicode)] static extern IntPtr SetText(IntPtr h,uint m,IntPtr w,string text,uint flags,uint ms,out IntPtr result);
    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h,out int pid);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr h,StringBuilder b,int n);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeout(IntPtr h,uint m,IntPtr w,IntPtr l,uint flags,uint ms,out IntPtr value);
    [StructLayout(LayoutKind.Sequential)] struct Rect { public int left,top,right,bottom; }
    [StructLayout(LayoutKind.Sequential)] struct Point { public int x,y; }
    [DllImport("user32.dll")] static extern bool GetMenuItemRect(IntPtr owner,IntPtr menu,uint index,out Rect rect);
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x,int y);
    [DllImport("user32.dll")] static extern bool GetCursorPos(out Point p);
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point point);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    [StructLayout(LayoutKind.Sequential)] struct Mouse { public int x,y; public uint data,flags,time; public IntPtr extra; }
    [StructLayout(LayoutKind.Sequential)] struct Input { public uint type; public Mouse mouse; }
    [DllImport("user32.dll")] static extern uint SendInput(uint count,Input[] inputs,int size);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern int GetMenuString(IntPtr m,uint idx,StringBuilder b,int n,uint flags);
    [DllImport("user32.dll")] static extern uint GetMenuItemID(IntPtr m,int at);
    [DllImport("user32.dll")] static extern uint GetMenuState(IntPtr m,uint id,uint flags);
    [DllImport("user32.dll")] static extern int GetMenuItemCount(IntPtr m);
    public static string Stage="waiting";
    static string ClassOf(IntPtr h){var b=new StringBuilder(128);GetClassName(h,b,b.Capacity);return b.ToString();}
    static string TextOf(IntPtr h){var b=new StringBuilder(32768);IntPtr n;
        return ReadText(h,13,new IntPtr(b.Capacity),b,2,500,out n)!=IntPtr.Zero?b.ToString():null;}
    public static string[] Controls(IntPtr dialog){
        var rows=new List<string>();EnumChildWindows(dialog,delegate(IntPtr h,IntPtr x){
            rows.Add(ClassOf(h)+":"+GetDlgCtrlID(h));return true;},IntPtr.Zero);return rows.ToArray();
    }
    public static bool FillSaveDialog(IntPtr dialog,string expected,string destination){
        IntPtr edit=IntPtr.Zero,ok=IntPtr.Zero;
        EnumChildWindows(dialog,delegate(IntPtr h,IntPtr x){
            if(!IsWindowVisible(h))return true;
            if(ClassOf(h)=="Button" && GetDlgCtrlID(h)==1)ok=h;
            if(ClassOf(h)!="Edit")return true;
            // Windows 11's DirectUI dialog has a ComboBox:0 / Edit:1001
            // filename field. The address bar's Edit:41477 is not this field.
            if(GetDlgCtrlID(h)==1001 && ClassOf(GetParent(h))=="ComboBox" && TextOf(h)==expected)edit=h;
            for(var p=h;p!=dialog && p!=IntPtr.Zero;p=GetParent(p)){
                int id=GetDlgCtrlID(p);
                if((id==1148 || id==1152) && TextOf(h)==expected){edit=h;break;}
            }
            return true;
        },IntPtr.Zero);
        if(edit==IntPtr.Zero || ok==IntPtr.Zero)return false;
        IntPtr n;
        if(SetText(edit,12,IntPtr.Zero,destination,2,1000,out n)==IntPtr.Zero || TextOf(edit)!=destination)
            throw new InvalidOperationException("Filename readback differs");
        return PostMessage(dialog,0x111,new IntPtr(1),ok);
    }
    public static bool SelectSaveAs(IntPtr popup,string label,int pid) {
        IntPtr menu;
        if(SendMessageTimeout(popup,0x01e1,IntPtr.Zero,IntPtr.Zero,2,500,out menu)==IntPtr.Zero ||
           menu==IntPtr.Zero || GetMenuItemCount(menu)!=2 || GetMenuItemID(menu,0)!=1){Stage="menu identity";return false;}
        var text=new StringBuilder(128);GetMenuString(menu,0,text,text.Capacity,0x400);
        if(text.ToString()!=label || (GetMenuState(menu,0,0x400)&3)!=0){Stage="label or disabled";return false;}
        // TrackPopupMenuEx consumes input in the menu owner's modal loop. Posted key
        // messages to #32768 can succeed without ever selecting a menu item.
        var previous=SetThreadDpiAwarenessContext(new IntPtr(-4));
        try {
            int foreground; GetWindowThreadProcessId(GetForegroundWindow(),out foreground);
            Rect r;
            if(foreground!=pid){Stage="foreign foreground";return false;}
            if(!GetMenuItemRect(IntPtr.Zero,menu,0,out r) ||
               r.right<=r.left || r.bottom<=r.top){Stage="item rect";return false;}
            var p=new Point{x=(r.left+r.right)/2,y=(r.top+r.bottom)/2};
            Point actual;
            if(WindowFromPoint(p)!=popup || !SetCursorPos(p.x,p.y) || !GetCursorPos(out actual) ||
               actual.x!=p.x || actual.y!=p.y || WindowFromPoint(actual)!=popup){Stage="point ownership";return false;}
            GetWindowThreadProcessId(GetForegroundWindow(),out foreground);
            if(foreground!=pid){Stage="foreground changed";return false;}
            var clicks=new[]{new Input{mouse=new Mouse{flags=2}},new Input{mouse=new Mouse{flags=4}}};
            Stage="mouse input";
            return SendInput(2,clicks,Marshal.SizeOf(typeof(Input)))==2;
        } finally {if(previous!=IntPtr.Zero)SetThreadDpiAwarenessContext(previous);}
    }
    public static IntPtr Find(int pid,string cls) {
        IntPtr result=IntPtr.Zero;
        EnumWindows(delegate(IntPtr h,IntPtr unused) {
            int owner; GetWindowThreadProcessId(h,out owner); if(owner!=pid || !IsWindowVisible(h))return true;
            var b=new StringBuilder(128); GetClassName(h,b,b.Capacity); if(b.ToString()!=cls)return true;
            result=h;return false;
        },IntPtr.Zero);
        return result;
    }
}
'@
$editType=[Windows.Automation.PropertyCondition]::new($ui::ControlTypeProperty,$type::Edit)
$fileId=[Windows.Automation.PropertyCondition]::new($ui::AutomationIdProperty,'1148')
$buttonId=[Windows.Automation.PropertyCondition]::new($ui::AutomationIdProperty,'1')
$picked=[bool]$DialogOnly
$seenMenu=$false
$seenDialog=$false
$observed=$false
$deadline=[DateTime]::UtcNow.AddSeconds(15)
do {
    if (!$picked) {
        $popup=[ReaderMenu]::Find($OwnerPid,'#32768')
        if ($popup -ne [IntPtr]::Zero) {
            $seenMenu=$true
            $menu=$ui::FromHandle($popup)
            if (!$observed) {
                $observed=$true
                $controls=@($menu.FindAll($scope::Subtree,[Windows.Automation.Condition]::TrueCondition) | ForEach-Object {
                    [ordered]@{type=$_.Current.ControlType.ProgrammaticName;name=$_.Current.Name;
                        enabled=$_.Current.IsEnabled;patterns=@($_.GetSupportedPatterns()|ForEach-Object {$_.ProgrammaticName})}
                })
                [IO.File]::WriteAllText("$Destination.menu.json",(ConvertTo-Json -InputObject $controls -Depth 4))
            }
            $named=[Windows.Automation.PropertyCondition]::new($ui::NameProperty,$MenuLabel)
            $option=$menu.FindFirst($scope::Descendants,$named)
            if ($option -and $option.Current.IsEnabled) {
                $option.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
                [ReaderMenu]::Stage="UIA menu item"
                $picked=$true
            } elseif ([ReaderMenu]::SelectSaveAs($popup,$MenuLabel,$OwnerPid) -or [ReaderMenu]::AccessibleAction($popup,$MenuLabel)) {
                $picked=$true
            }
        }
    } else {
        $dialog=[ReaderMenu]::Find($OwnerPid,'#32770')
        if ($dialog -ne [IntPtr]::Zero) {
            if (!$seenDialog) {
                [IO.File]::WriteAllText("$Destination.controls.json",(ConvertTo-Json -InputObject @([ReaderMenu]::Controls($dialog))))
                [IO.File]::WriteAllText("$Destination.selection.json",(ConvertTo-Json -InputObject @{
                    menuSeen=$seenMenu; selector=([ReaderMenu]::Stage); dialogObserved=$true; dialogOnly=[bool]$DialogOnly}))
            }
            $seenDialog=$true
            if ([ReaderMenu]::FillSaveDialog($dialog,$SuggestedName,$Destination)) {return}
            $top=$ui::FromHandle($dialog)
            $name=$top.FindFirst($scope::Descendants,$fileId)
            $button=$top.FindFirst($scope::Descendants,$buttonId)
            if (!$name -or !$button) {continue}
            if ($name.Current.ControlType -ne $type::Edit) {$name=$name.FindFirst($scope::Descendants,$editType)}
            if (!$name) {continue}
            $value=$name.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern)
            if ($value.Current.Value -ne $SuggestedName) {continue}
            $value.SetValue($Destination)
            if ($value.Current.Value -ne $Destination) { throw 'Could not set attachment destination' }
            $button.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
            return
        }
    }
    Start-Sleep -Milliseconds 80
} while ([DateTime]::UtcNow -lt $deadline)
throw "Workspace Save As did not finish (menu: $seenMenu; action sent: $picked; dialog: $seenDialog; guard: $([ReaderMenu]::Stage); MSAA: $([ReaderMenu]::AccessibilityState))"
