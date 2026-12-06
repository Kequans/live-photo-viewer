// SPDX-License-Identifier: GPL-3.0-only
using System;
using System.Diagnostics;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Windows.Forms;
using Microsoft.Win32;

namespace ShikuangViewer
{
    internal static class DesktopIntegration
    {
        private const string Title = "实况照片灯箱";
        private const string RegisteredName = "ShikuangViewer";
        private const string Capabilities = @"Software\ShikuangViewer\Capabilities";
        private const string ProgId = "ShikuangViewer.Media";

        [DllImport("shell32.dll")]
        private static extern void SHChangeNotify(int change, uint flags, IntPtr first, IntPtr second);

        internal static void Run(Item command, string patterns, IWin32Window owner)
        {
            try
            {
                if (command == Item.About) ShowAbout(owner);
                else if (command == Item.DefaultApp) OpenDefaults(patterns);
            }
            catch (Exception error)
            {
                MessageBox.Show(owner, error.Message, Title, MessageBoxButtons.OK, MessageBoxIcon.Warning);
            }
        }

        private static void OpenDefaults(string patterns)
        {
            string executable = "\"" + Application.ExecutablePath + "\"";
            string icon = executable + ",0";
            using (var type = Registry.CurrentUser.CreateSubKey(@"Software\Classes\" + ProgId))
            {
                type.SetValue("", "照片或视频");
                using (var key = type.CreateSubKey("DefaultIcon")) key.SetValue("", icon);
                using (var key = type.CreateSubKey(@"shell\open\command")) key.SetValue("", executable + " \"%1\"");
                using (var key = type.CreateSubKey("Application")) {
                    key.SetValue("ApplicationName", Title);
                    key.SetValue("ApplicationIcon", icon);
                }
            }
            using (var app = Registry.CurrentUser.CreateSubKey(Capabilities))
            {
                app.SetValue("ApplicationName", Title);
                app.SetValue("ApplicationIcon", icon);
                app.SetValue("ApplicationDescription", "浏览实况照片、普通照片和视频");
                using (var types = app.CreateSubKey("FileAssociations"))
                    foreach (string pattern in patterns.Split(';')) types.SetValue(pattern.Substring(1), ProgId);
            }
            using (var apps = Registry.CurrentUser.CreateSubKey(@"Software\RegisteredApplications"))
                apps.SetValue(RegisteredName, Capabilities);
            SHChangeNotify(0x08000000, 0, IntPtr.Zero, IntPtr.Zero); // SHCNE_ASSOCCHANGED
            try { Open("ms-settings:defaultapps?registeredAppUser=" + Uri.EscapeDataString(RegisteredName)); }
            catch (System.ComponentModel.Win32Exception) { Open("ms-settings:defaultapps"); }
        }

        private static void Open(string target)
        {
            using (Process.Start(new ProcessStartInfo(target) { UseShellExecute = true })) { }
        }

        private static void ShowAbout(IWin32Window owner)
        {
            using (var font = new Font("Microsoft YaHei UI", 9F))
            using (var heading = new Font(font.FontFamily, 15F, FontStyle.Bold))
            using (var icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath))
            using (var picture = icon.ToBitmap())
            using (var dialog = new Form {
                Text = "关于实况照片灯箱", Icon = icon, Font = font, BackColor = Color.White,
                AutoScaleDimensions = new SizeF(96,96), AutoScaleMode = AutoScaleMode.Dpi,
                ClientSize = new Size(344,249), StartPosition = FormStartPosition.CenterParent,
                FormBorderStyle = FormBorderStyle.FixedDialog, MaximizeBox = false, MinimizeBox = false,
                ShowInTaskbar = false
            })
            {
                dialog.Controls.Add(new PictureBox { Image = picture, SizeMode = PictureBoxSizeMode.Zoom,
                    Bounds = new Rectangle(22, 21, 44, 44) });
                var version = typeof(DesktopIntegration).Assembly.GetName().Version;
                dialog.Controls.Add(new AntdUI.Label { Text = Title, Font = heading, Bounds = new Rectangle(80,14,240,34) });
                dialog.Controls.Add(new AntdUI.Label { Text = "版本 " + version.ToString(3), Bounds = new Rectangle(82,48,210,24) });
                AddText(dialog, "作者", 88);
                AddLink(dialog, "@Kequans", "https://github.com/Kequans", 88);
                AddText(dialog, "致谢", 125);
                AddLink(dialog, "live-photo-box", "https://github.com/lengxiqwq/live-photo-box", 125);
                dialog.Controls.Add(new AntdUI.Label { Text = "Codex", AccessibleName = "Codex", Bounds = new Rectangle(84,155,170,24) });
                var close = new AntdUI.Button { Text = "关闭", Radius = 6, BorderWidth = 1,
                    Bounds = new Rectangle(242,196,80,36), TabStop = true };
                close.Click += (s,e) => dialog.Close();
                dialog.Controls.Add(close);
                dialog.KeyPreview = true;
                dialog.KeyDown += (s,e) => { if (e.KeyCode == Keys.Escape) dialog.Close(); };
                dialog.ShowDialog(owner);
            }
        }

        private static void AddText(Form dialog, string text, int y)
        {
            dialog.Controls.Add(new AntdUI.Label { Text = text, ForeColor = Color.DimGray,
                Bounds = new Rectangle(24,y,56,24) });
        }

        private static void AddLink(Form dialog, string text, string url, int y)
        {
            var link = new LinkLabel { Text = text, AutoSize = true, Location = new Point(82,y+4),
                LinkColor = Color.FromArgb(9,88,217), AccessibleDescription = url };
            link.LinkClicked += (s,e) => {
                try { Open(url); }
                catch (Exception error) { MessageBox.Show(dialog,error.Message,Title); }
            };
            dialog.Controls.Add(link);
        }
    }
}
