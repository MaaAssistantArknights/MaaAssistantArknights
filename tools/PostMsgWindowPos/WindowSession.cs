using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;

// MAA's pre/post task scripts start and stop this window-only session.
// The game continues drawing for PrintWindow. Its window cannot cover other applications.
internal static class WindowSession
{
    const int ExStyle = -20, Layered = 0x80000, Transparent = 0x20, NoActivate = 0x08000000;
    // NOACTIVATE normally suppresses the taskbar button. APPWINDOW keeps the
    // real game window represented in Explorer while other apps hold focus.
    const int AppWindow = 0x00040000;
    const int Flags = Layered | Transparent | NoActivate | AppWindow;
    [DllImport("user32.dll")] static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr window);
    [DllImport("user32.dll")] static extern bool ShowWindowAsync(IntPtr h, int cmd);
    [DllImport("user32.dll", SetLastError=true)] static extern int GetWindowLongW(IntPtr h, int index);
    [DllImport("user32.dll", SetLastError=true)] static extern int SetWindowLongW(IntPtr h, int index, int style);
    [DllImport("user32.dll", SetLastError=true)] static extern bool SetLayeredWindowAttributes(IntPtr h, uint key, byte alpha, uint flags);
    [DllImport("user32.dll", SetLastError=true)] static extern bool GetLayeredWindowAttributes(IntPtr h, out uint key, out byte alpha, out uint flags);
    [DllImport("user32.dll", SetLastError=true)] static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int width, int height, uint flags);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out int pid);
    [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    [StructLayout(LayoutKind.Sequential)] internal struct Bounds
    {
        public int Left, Top, Right, Bottom;
        public int Width { get { return Right-Left; } }
        public int Height { get { return Bottom-Top; } }
    }
    [DllImport("user32.dll",SetLastError=true)] internal static extern bool GetWindowRect(IntPtr h,out Bounds bounds);
    [DllImport("user32.dll",SetLastError=true)] internal static extern bool GetClientRect(IntPtr h,out Bounds bounds);

    internal sealed class TaskWindowSize
    {
        const uint KeepFocusAndOrder=0x14, KeepPosition=0x02;
        Bounds original;
        bool changed, tracked;

        public void Prepare(IntPtr h)
        {
            // The game's framed fullscreen setting can produce a 1918x1057
            // client on a 1920x1080 monitor. MAA checks the client, not the monitor.
            Bounds client;
            if (!GetClientRect(h,out client)) throw new Win32Exception(Marshal.GetLastWin32Error());
            if (!GetWindowRect(h,out original)) throw new Win32Exception(Marshal.GetLastWin32Error());
            tracked=true;
            if ((GetWindowLongW(h,-16) & 0x00c00000)!=0x00c00000 ||
                client.Width<1280 || client.Height<720 || (long)client.Width*9==(long)client.Height*16) return;
            int width=1280+original.Width-client.Width;
            int height=720+original.Height-client.Height;
            changed=true;
            if (!SetWindowPos(h,IntPtr.Zero,0,0,width,height,KeepFocusAndOrder|KeepPosition))
                throw new Win32Exception(Marshal.GetLastWin32Error());
            // Wait for the game thread to finish handling the resize before MAA connects.
            for (int i=0;i<20;i++) {
                Thread.Sleep(25);
                if (GetClientRect(h,out client) && client.Width==1280 && client.Height==720) {
                    Thread.Sleep(100);
                    if (GetClientRect(h,out client) && client.Width==1280 && client.Height==720) return;
                }
            }
            throw new InvalidOperationException("Game did not retain the 1280x720 client");
        }

        public void Restore(IntPtr h)
        {
            if (!tracked || IsIconic(h)) return;
            // A stopped controller can leave even a native fullscreen window offscreen.
            Bounds current;
            if (!GetWindowRect(h,out current)) throw new Win32Exception(Marshal.GetLastWin32Error());
            const uint NoSize=1, NoChangingNotification=0x400;
            if ((changed || current.Left!=original.Left || current.Top!=original.Top) &&
                !SetWindowPos(h,IntPtr.Zero,original.Left,original.Top,original.Width,original.Height,
                              KeepFocusAndOrder | (changed ? 0u : NoSize|NoChangingNotification)))
                throw new Win32Exception(Marshal.GetLastWin32Error());
            changed=tracked=false;
        }
    }
    static readonly string Root = Directory.GetParent(AppDomain.CurrentDomain.BaseDirectory.TrimEnd(Path.DirectorySeparatorChar)).FullName;

    static Process FindOwner()
    {
        string expected = Path.Combine(Root, "MAA.exe");
        foreach (Process p in Process.GetProcessesByName("MAA"))
        {
            try { if (String.Equals(p.MainModule.FileName, expected, StringComparison.OrdinalIgnoreCase)) return p; }
            catch (Win32Exception) { }
            catch (InvalidOperationException) { }
            p.Dispose();
        }
        return null;
    }

    static bool SameGame(IntPtr window, int pid)
    {
        int actual;
        return GetWindowThreadProcessId(window, out actual) != 0 && pid == actual;
    }

    static bool UsesBackgroundInput()
    {
        var json = new JavaScriptSerializer();
        var config = json.Deserialize<Dictionary<string,object>>(File.ReadAllText(Path.Combine(Root,"config","gui.new.json")));
        var profiles=(Dictionary<string,object>)config["Configurations"];
        var current=(Dictionary<string,object>)profiles[(string)config["Current"]];
        var gui=(Dictionary<string,object>)current["Gui"];
        var connection=(Dictionary<string,object>)gui["ConnectSettings"];
        if (!Object.Equals(connection["Config"],"PC")) return false;
        var extras=(Dictionary<string,object>)connection["Extras"];
        var win32=(Dictionary<string,object>)extras["Win32Extra"];
        object mouse=win32["MouseMethod"];
        return (Object.Equals(mouse,"PostMessageWithWindowPos") || Object.Equals(mouse,"AnchoredTouch"))
               && Object.Equals(win32["ScreencapMethod"],"PrintWindow");
    }

    static long LogLength(string path)
    {
        return File.Exists(path) ? new FileInfo(path).Length : 0;
    }

    static bool CoreStarted(string path, ref long offset)
    {
        if (!File.Exists(path)) return false;
        using (var stream = new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite | FileShare.Delete))
        {
            if (stream.Length < offset) offset = 0;
            stream.Position = offset;
            using (var reader = new StreamReader(stream,Encoding.UTF8))
            {
                string text = reader.ReadToEnd();
                offset = Math.Max(0,stream.Position - 64);
                return text.Contains("Start | block") || text.Contains("Start | non block");
            }
        }
    }

    static void SetStyle(IntPtr h, int value)
    {
        SetWindowLongW(h, ExStyle, value);
        if (GetWindowLongW(h, ExStyle) != value) throw new Win32Exception(Marshal.GetLastWin32Error());
    }

    static void Hold(Process owner, Process game, EventWaitHandle ready, EventWaitHandle stop)
    {
        IntPtr h = game.MainWindowHandle;
        if (!SameGame(h,game.Id) || game.MainWindowTitle != "明日方舟") throw new InvalidOperationException("Unexpected game window");
        int original = GetWindowLongW(h, ExStyle);
        uint key=0, attrs=0;
        byte alpha=255;
        if ((original & Layered)!=0 && !GetLayeredWindowAttributes(h,out key,out alpha,out attrs))
            throw new InvalidOperationException("Existing layered attributes cannot be restored");
        bool minimized = IsIconic(h);
        IntPtr previousForeground = GetForegroundWindow();
        if (previousForeground==h) previousForeground=owner.MainWindowHandle;
        int added = Flags & ~original;
        string coreLog = Path.Combine(Root,"debug","asst.log");
        long offset = LogLength(coreLog);
        bool started = !owner.ProcessName.Equals("MAA", StringComparison.OrdinalIgnoreCase);
        var startupTime = Stopwatch.StartNew();
        var size=new TaskWindowSize();
        try
        {
            SetStyle(h, original | Flags);
            if (!SetLayeredWindowAttributes(h,0,0,2)) throw new Win32Exception(Marshal.GetLastWin32Error());
            if (GetForegroundWindow()==h && !IsIconic(h))
            {
                ShowWindowAsync(h,6);
                for (int i=0; i<80 && !IsIconic(h); ++i) Thread.Sleep(25);
            }
            if (IsIconic(h))
            {
                ShowWindowAsync(h,4);
                for (int i=0; i<80 && IsIconic(h); ++i) Thread.Sleep(25);
            }
            // HWND_BOTTOM, no move, no resize, no activation.
            if (!SetWindowPos(h,new IntPtr(1),0,0,0,0,0x213)) throw new Win32Exception(Marshal.GetLastWin32Error());
            for (int i=0;i<80 && (GetForegroundWindow()==h || IsIconic(h));++i)
            {
                if (GetForegroundWindow()==h && previousForeground!=IntPtr.Zero)
                    SetForegroundWindow(previousForeground);
                Thread.Sleep(25);
            }
            if (GetForegroundWindow()==h || IsIconic(h))
                throw new InvalidOperationException("Game did not enter the background (foreground="+(GetForegroundWindow()==h)+", iconic="+IsIconic(h)+")");
            size.Prepare(h);
            using (var active=new EventWaitHandle(true,EventResetMode.ManualReset,@"Local\MAA.WindowSession."+owner.Id+".active"))
            {
                ready.Set();
                // The GUI may activate the game between pre-run and AttachWindow.
                // Only return focus if the transparent game actually took it.
                var attaching = Stopwatch.StartNew();
                while (attaching.ElapsedMilliseconds<4000 && !stop.WaitOne(15) &&
                       !owner.HasExited && !game.HasExited && SameGame(h,game.Id))
                {
                    IntPtr focus=GetForegroundWindow();
                    if (focus==h && previousForeground!=IntPtr.Zero && !IsIconic(previousForeground))
                        SetForegroundWindow(previousForeground);
                    else if (focus!=h && focus!=IntPtr.Zero) previousForeground=focus;
                }
                while (!stop.WaitOne(250) && !owner.HasExited && !game.HasExited && SameGame(h,game.Id))
                {
                    IntPtr focus=GetForegroundWindow();
                    if (focus!=h && focus!=IntPtr.Zero) previousForeground=focus;
                    if (!started)
                    {
                        started = CoreStarted(coreLog,ref offset);
                        // A connection or empty-queue failure can precede MAA's normal post-run hook.
                        if (!started && startupTime.Elapsed.TotalMinutes>2) break;
                    }
                }
                active.Reset();
            }
        }
        finally
        {
            if (SameGame(h,game.Id))
            {
                try { size.Restore(h); }
                finally
                {
                    if (minimized) ShowWindowAsync(h,6);
                    if (GetForegroundWindow()==h && previousForeground!=IntPtr.Zero) SetForegroundWindow(previousForeground);
                    if ((original & Layered)!=0) SetLayeredWindowAttributes(h,key,alpha,attrs);
                    SetStyle(h, GetWindowLongW(h,ExStyle) & ~added);
                }
            }
        }
    }

    static int Run(string[] args)
    {
        if (args.Length==0) return 2;
        if (args[0]=="check-profile") return UsesBackgroundInput() ? 0 : 1;
        if (args[0]=="start" && args.Length==1 && !UsesBackgroundInput()) return 0;
        using (Process owner=args.Length>=2 ? Process.GetProcessById(Int32.Parse(args[1])) : FindOwner())
        {
            if (owner==null) return 1;
            string prefix=@"Local\MAA.WindowSession."+owner.Id+".";
            if (args[0]=="stop")
            {
                EventWaitHandle end;
                if (EventWaitHandle.TryOpenExisting(prefix+"stop",out end))
                    using (end) { end.Set(); }
                return 0;
            }
            using (Process game=Process.GetProcessesByName("Arknights").FirstOrDefault(p=>p.MainWindowTitle=="明日方舟"))
            {
                if (game==null) return 1;
                if (args[0]=="hold")
                {
                    using (var ready=EventWaitHandle.OpenExisting(prefix+"ready"))
                    using (var stop=new EventWaitHandle(false,EventResetMode.ManualReset,prefix+"stop"))
                        Hold(owner,game,ready,stop);
                    return 0;
                }
                if (args[0]!="start") return 2;
                EventWaitHandle existing;
                if (EventWaitHandle.TryOpenExisting(prefix+"stop",out existing))
                    using (existing) { return existing.WaitOne(0) ? 1 : 0; }
                using (var ready=new EventWaitHandle(false,EventResetMode.ManualReset,prefix+"ready"))
                using (var child=Process.Start(new ProcessStartInfo {
                    FileName=typeof(WindowSession).Assembly.Location,Arguments="hold "+owner.Id,UseShellExecute=false,CreateNoWindow=true,
                    RedirectStandardInput=true,RedirectStandardOutput=true,RedirectStandardError=true
                }))
                {
                    for (int i=0;i<100 && !child.HasExited;++i) if (ready.WaitOne(50)) return 0;
                    EventWaitHandle stop;
                    if (EventWaitHandle.TryOpenExisting(prefix+"stop",out stop))
                        using (stop) { stop.Set(); }
                    return 1;
                }
            }
        }
    }

    static int Main(string[] args)
    {
        try { SetThreadDpiAwarenessContext(new IntPtr(-4)); return Run(args); }
        catch (Exception e)
        {
            File.AppendAllText(Path.Combine(AppDomain.CurrentDomain.BaseDirectory,"window-errors.log"),
                               DateTime.Now.ToString("s")+" "+e.Message+Environment.NewLine);
            return 1;
        }
    }
}
