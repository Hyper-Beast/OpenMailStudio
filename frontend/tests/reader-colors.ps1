param([int]$HostPid,[int]$Detached,[string]$Png)
# Sample the visible synthetic body, not the trusted shell's DOM or another app.
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Text;
public class ColorBody {
  delegate bool Visit(IntPtr h,IntPtr p);
  [DllImport("user32")] static extern bool EnumWindows(Visit f,IntPtr p);
  [DllImport("user32")] static extern bool EnumChildWindows(IntPtr h,Visit f,IntPtr p);
  [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr h,out int pid);
  [DllImport("user32",CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr h,StringBuilder s,int n);
  [DllImport("user32")] static extern IntPtr GetWindow(IntPtr h,int which);
  [DllImport("user32")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32")] static extern bool ClientToScreen(IntPtr h,ref Point p);
  [StructLayout(LayoutKind.Sequential)] struct Rect { public int x,y,r,b; }
  [DllImport("user32")] static extern bool GetClientRect(IntPtr h,out Rect r);
  [DllImport("user32")] static extern bool GetWindowRect(IntPtr h,out Rect r);
  [DllImport("user32")] static extern bool PrintWindow(IntPtr h,IntPtr dc,uint flags);
  [DllImport("user32")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
  static string Cls(IntPtr h){var s=new StringBuilder(100);GetClassName(h,s,100);return s.ToString();}
  public static Bitmap Grab(int pid,bool detached) {
    Bitmap bmp=null;
    EnumWindows(delegate(IntPtr w,IntPtr arg){
      int id;GetWindowThreadProcessId(w,out id);
      if(id!=pid || Cls(w)!="OpenMailStudioWorkspace" || (GetWindow(w,4)!=IntPtr.Zero)!=detached)return true;
      EnumChildWindows(w,delegate(IntPtr h,IntPtr unused){
        if(Cls(h)!="OpenMailStudioWorkspaceBody" || !IsWindowVisible(h))return true;
        Rect r; GetClientRect(h,out r); Point start=new Point();ClientToScreen(h,ref start);
        int width=Math.Min(460,r.r),height=Math.Min(250,r.b);
        if(width<150 || height<120)return true;
        Rect window;GetWindowRect(w,out window);
        var box=new Rectangle(start.X-window.x,start.Y-window.y,width,height);
        using(var full=new Bitmap(window.r-window.x,window.b-window.y)){
          if(!new Rectangle(0,0,full.Width,full.Height).Contains(box))return true;
          using(var g=Graphics.FromImage(full)){
            var dc=g.GetHdc();bool ok;try{ok=PrintWindow(w,dc,2);}finally{g.ReleaseHdc(dc);}
            if(!ok)return true;
          }
          bmp=full.Clone(box,full.PixelFormat);
        }
        return false;
      },IntPtr.Zero);
      return bmp==null;
    },IntPtr.Zero);
    return bmp;
  }
  public static int[] Read(Bitmap b) {
    int sx=-1,sy=-1;
    for(int y=0;y<b.Height && sy<0;y++)for(int x=0;x<b.Width;x++)
      if((b.GetPixel(x,y).ToArgb()&0xffffff)==0x872b53){sx=x;sy=y;break;}
    if(sx<0)return null;
    int end=sx;while(end<b.Width && (b.GetPixel(end,sy).ToArgb()&0xffffff)==0x872b53)end++;
    double scale=(end-sx)/24.0;
    if(scale<0.5 || sy+160*scale>b.Height || sx+264*scale>b.Width)return null;
    var count=new int[32];
    for(int row=0;row<6;row++)for(int y=sy+(int)Math.Ceiling((16+row*24)*scale);
      y<sy+(int)Math.Floor((40+row*24)*scale);y++)for(int x=sx;x<sx+264*scale;x++){
      var c=b.GetPixel(x,y);int rgb=c.ToArgb()&0xffffff;
      int label=5*(int)((x-sx)/(88*scale))+row;
      if(row<5 && rgb==0)count[label]++;
      if(row<5 && Math.Max(c.R,Math.Max(c.G,c.B))-Math.Min(c.R,Math.Min(c.G,c.B))>12)count[15+label]++;
      if(row<5 && c.R==c.G && c.G==c.B && c.R!=0 && c.R!=255)count[30]++;
      if(row==5 && rgb==0x187544)count[31]++;
    }
    return count;
  }
}
'@
$old=[ColorBody]::SetThreadDpiAwarenessContext([IntPtr](-4))
try {
    for ($i=0;$i -lt 12;$i++) {
        $bmp=[ColorBody]::Grab($HostPid,[bool]$Detached)
        if ($bmp) {
            try {
                $counts=[ColorBody]::Read($bmp)
                if ($null -ne $counts) {
                    $bmp.Save($Png,[Drawing.Imaging.ImageFormat]::Png)
                    [ordered]@{black=$counts[0..14];fringe=$counts[15..29];gray=$counts[30];
                        intentionalGreen=$counts[31]} | ConvertTo-Json -Compress
                    return
                }
            } finally {$bmp.Dispose()}
        }
        Start-Sleep -Milliseconds 200
    }
    throw 'The visible synthetic color ruler could not be sampled'
} finally {[void][ColorBody]::SetThreadDpiAwarenessContext($old)}
