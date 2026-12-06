// SPDX-License-Identifier: GPL-3.0-only
using System;
using System.ComponentModel;
using System.IO;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Windows.Forms;

namespace ShikuangViewer
{
    internal static class Program
    {
        [STAThread]
        private static int Main()
        {
            try
            {
                AppDomain.CurrentDomain.AssemblyResolve += (sender, e) =>
                    new AssemblyName(e.Name).Name == "AntdUI" ? Assembly.Load(Resource("AntdUI.dll")) : null;
                return Start();
            }
            catch (Exception e)
            {
                MessageBox.Show("无法启动播放器。\r\n" + e.GetBaseException().Message,
                    "实况照片灯箱", MessageBoxButtons.OK, MessageBoxIcon.Error);
                return 1;
            }
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        private static int Start()
        {
            Native.SetProcessDPIAware();
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            string core = InstallCore(Resource("ViewerCore.dll"));
            // The core's dependencies are Windows system DLLs.
            IntPtr module = Native.LoadLibraryEx(core, IntPtr.Zero, 0x800);
            if (module == IntPtr.Zero) throw new Win32Exception();
            IntPtr entry = Native.GetProcAddress(module, "RunViewer");
            if (entry == IntPtr.Zero) throw new Win32Exception();
            var run = (Native.Run)Marshal.GetDelegateForFunctionPointer(entry, typeof(Native.Run));
            using (var panel = new PlaybackDock())
            {
                var api = panel.Callbacks();
                int result = run(ref api);
                GC.KeepAlive(api);
                return result;
            }
        }

        private static byte[] Resource(string name)
        {
            using (var input = typeof(Program).Assembly.GetManifestResourceStream(name))
            using (var output = new MemoryStream())
            {
                if (input == null) throw new InvalidDataException("程序包缺少 " + name);
                input.CopyTo(output);
                return output.ToArray();
            }
        }

        private static string InstallCore(byte[] image)
        {
            string hash;
            using (var sha = SHA256.Create()) hash = BitConverter.ToString(sha.ComputeHash(image)).Replace("-", "");
            string dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "ShikuangViewer", "bin", hash);
            Directory.CreateDirectory(dir);
            string file = Path.Combine(dir, "ViewerCore.dll");
            if (!File.Exists(file))
            {
                string staged = Path.Combine(dir, Guid.NewGuid().ToString("N") + ".tmp");
                try
                {
                    File.WriteAllBytes(staged, image);
                    try { File.Move(staged, file); }
                    catch (IOException) { if (!File.Exists(file)) throw; }
                }
                finally { File.Delete(staged); }
            }
            using (var stream = File.OpenRead(file))
            using (var sha = SHA256.Create())
                if (BitConverter.ToString(sha.ComputeHash(stream)).Replace("-", "") != hash)
                    throw new InvalidDataException("播放组件校验失败：" + file);
            return file;
        }
    }

    internal static class Native
    {
        internal delegate IntPtr Create(IntPtr owner);
        internal delegate IntPtr GetControl(int id);
        internal delegate void Caption(IntPtr control, [MarshalAs(UnmanagedType.LPWStr)] string text);
        internal delegate void Enable(IntPtr control, bool enabled);
        internal delegate int Measure(int width, bool fullscreen, bool seek, bool sidebar);
        internal delegate void Progress(int maximum, int value);
        internal delegate void Folder(IntPtr entries, int count, int selected);
        internal delegate void SelectRow(int index);
        internal delegate void Thumbnail(int index, IntPtr bitmap, bool live);
        internal delegate int Shortcuts(IntPtr keys);
        internal delegate void DesktopAction(int command, [MarshalAs(UnmanagedType.LPWStr)] string patterns);
        [StructLayout(LayoutKind.Sequential)]
        internal struct Api
        {
            public Create Create;
            public GetControl Control;
            public Caption Caption;
            public Enable Enable;
            public Measure Measure;
            public Progress Progress;
            public Folder Folder;
            public SelectRow Select;
            public Thumbnail Thumbnail;
            public Shortcuts Shortcuts;
            public DesktopAction DesktopAction;
        }
        internal delegate int Run(ref Api ui);

        [DllImport("user32")] internal static extern bool SetProcessDPIAware();
        [DllImport("user32", SetLastError = true)] internal static extern IntPtr SetParent(IntPtr child, IntPtr owner);
        [DllImport("user32", CharSet = CharSet.Unicode)]
        internal static extern IntPtr SendMessage(IntPtr hwnd, int msg, IntPtr w, IntPtr l);
        [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)]
        internal static extern IntPtr LoadLibraryEx(string name, IntPtr file, uint flags);
        [DllImport("kernel32", CharSet = CharSet.Ansi, ExactSpelling = true, SetLastError = true)]
        internal static extern IntPtr GetProcAddress(IntPtr module, string name);
    }
}
