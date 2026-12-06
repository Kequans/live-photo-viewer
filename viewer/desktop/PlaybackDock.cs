// SPDX-License-Identifier: GPL-3.0-only
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Windows.Forms;
using Button = AntdUI.Button;
using Label = AntdUI.Label;

namespace ShikuangViewer
{
    internal enum Item
    {
        Open = 101, Play, Fullscreen, Sidebar, List, Keys, Previous, Next, Timeline, Counter, Status, Time,
        Speed, Replay, FramePrevious, FrameNext, DefaultApp, About
    }

    internal sealed class PlaybackDock : Panel
    {
        private readonly Dictionary<Item, Control> controls = new Dictionary<Item, Control>();
        private readonly ToolTip hints = new ToolTip();
        private readonly Font chromeFont = new Font("Microsoft YaHei UI", 9F);
        private readonly Font timeFont = new Font("Segoe UI", 9F);
        private readonly SeekBar slider;
        private readonly ThumbnailList files = new ThumbnailList();
        private IntPtr owner;
        private float scale;
        private bool compact;
        private const int Command = 0x0111;

        internal PlaybackDock()
        {
            DoubleBuffered = true;
            Font = chromeFont;
            BackColor = Color.White;
            TabStop = false;
            AddButton(Item.Sidebar, "缩略图", "AppstoreOutlined");
            AddButton(Item.Open, "打开文件", "FolderOpenOutlined");
            AddButton(Item.Previous, "上一项", "LeftOutlined");
            AddButton(Item.Play, "播放 LIVE", "CaretRightFilled");
            AddButton(Item.Next, "下一项", "RightOutlined");
            AddButton(Item.Fullscreen, "全屏", "FullscreenOutlined");
            AddButton(Item.Keys, "快捷键", "SettingOutlined");
            AddButton(Item.Speed, "1×", null);
            hints.SetToolTip(controls[Item.Speed], "播放速度");
            slider = new SeekBar { AccessibleName = "播放进度", AccessibleRole = AccessibleRole.Slider,
                LineSize = 4, DotSize = 12, DotSizeActive = 15, TabStop = true, WheelModifyEnabled = false };
            Add(Item.Timeline, slider);
            AddLabel(Item.Time, "", ContentAlignment.MiddleRight);
            AddLabel(Item.Status, "选择照片或视频", ContentAlignment.MiddleLeft);
            AddLabel(Item.Counter, "", ContentAlignment.MiddleRight);
            controls[Item.Time].Font = timeFont;
            files.Font = chromeFont;
        }

        protected override CreateParams CreateParams
        {
            get { var p = base.CreateParams; p.ExStyle |= 0x10000; return p; } // WS_EX_CONTROLPARENT
        }

        private void Add(Item id, Control control)
        {
            controls.Add(id, control);
            control.Tag = id;
            control.TabIndex = Controls.Count;
            Controls.Add(control);
        }

        private void AddButton(Item id, string name, string icon)
        {
            var b = new ActionButton {
                AccessibleRole = AccessibleRole.PushButton, AccessibleName = name, Text = name,
                Radius = 7, IconSvg = icon, TabStop = true, Cursor = Cursors.Hand,
                Type = id == Item.Play ? AntdUI.TTypeMini.Primary : AntdUI.TTypeMini.Default,
                BorderWidth = id == Item.Open ? 1 : 0
            };
            b.Click += (sender, e) => Native.SendMessage(owner, Command, (IntPtr)id, IntPtr.Zero);
            Add(id, b);
            hints.SetToolTip(b, name);
        }

        private void AddLabel(Item id, string caption, ContentAlignment align)
        {
            Add(id, new Label { Text = caption, AccessibleName = caption, AccessibleRole = AccessibleRole.StaticText,
                TextAlign = align, TextMultiLine = id == Item.Time, AutoEllipsis = true, TabStop = false,
                ForeColor = Color.FromArgb(78, 87, 103) });
        }

        internal Native.Api Callbacks()
        {
            return new Native.Api {
                Create = Attach, Control = id => (Item)id == Item.List ? files.Handle : controls[(Item)id].Handle,
                Caption = SetCaption,
                Enable = (hwnd, value) => { var c = FromHandle(hwnd); if (c != null) c.Enabled = value; },
                Progress = slider.Display, Measure = Arrange,
                Folder = files.SetFolder, Select = files.SelectRow, Thumbnail = files.SetThumbnail,
                Shortcuts = ShowShortcuts,
                DesktopAction = (id, patterns) => DesktopIntegration.Run((Item)id, patterns, new WindowOwner(owner))
            };
        }

        private IntPtr Attach(IntPtr host)
        {
            owner = host;
            slider.Owner = host;
            var hwnd = Handle;
            Native.SetParent(hwnd, host);
            files.Attach(host);
            using (var graphics = CreateGraphics()) scale = graphics.DpiX / 96F;
            return hwnd;
        }

        private void SetCaption(IntPtr hwnd, string text)
        {
            var c = FromHandle(hwnd);
            if (c == null || c.AccessibleName == text) return;
            c.AccessibleName = text;
            if (c is Button b)
            {
                Item id = (Item)b.Tag;
                b.Text = ButtonText(id, text);
                hints.SetToolTip(b, id == Item.Speed ? "播放速度 · " + text : text);
                if (id == Item.Play)
                    b.IconSvg = text.StartsWith("暂停") ? "PauseOutlined" :
                        text.StartsWith("重播") ? "ReloadOutlined" : "CaretRightFilled";
            }
            else c.Text = text;
        }

        private int ShowShortcuts(IntPtr keys)
        {
            using (var dialog = new Form {
                Text = "快捷键", Font = chromeFont, BackColor = Color.White,
                FormBorderStyle = FormBorderStyle.FixedDialog, MaximizeBox = false, MinimizeBox = false,
                ShowInTaskbar = false, StartPosition = FormStartPosition.CenterParent,
                ClientSize = new Size(Px(316), Px(300)), KeyPreview = true
            })
            {
                int chosen = 0;
                string[] actions = { "上一项", "下一项", "播放 / 暂停", "缩略图", "从头重播" };
                for (int i = 0; i < actions.Length; i++)
                {
                    int y = Px(12 + 45 * i);
                    var label = new Label { Text = actions[i], TextAlign = ContentAlignment.MiddleLeft };
                    label.SetBounds(Px(18), y, Px(160), Px(36));
                    dialog.Controls.Add(label);
                    int key = i == 4 ? 'R' : System.Runtime.InteropServices.Marshal.ReadByte(keys, i);
                    var b = new Button { Text = ((Keys)key).ToString(), Radius = 6, BorderWidth = 1,
                        Enabled = i < 4, AccessibleName = actions[i] + " " + ((Keys)key), TabStop = i < 4 };
                    int choice = i + 1;
                    b.Click += (s, e) => { chosen = choice; dialog.Close(); };
                    b.SetBounds(Px(206), y, Px(90), Px(36));
                    dialog.Controls.Add(b);
                }
                var reset = new Button { Text = "恢复默认快捷键", Radius = 6, BorderWidth = 1, TabStop = true };
                reset.SetBounds(Px(16), Px(248), Px(145), Px(36));
                reset.Click += (s, e) => { chosen = 5; dialog.Close(); };
                dialog.Controls.Add(reset);
                dialog.KeyDown += (s, e) => { if (e.KeyCode == Keys.Escape) dialog.Close(); };
                dialog.ShowDialog(new WindowOwner(owner));
                return chosen;
            }
        }

        private sealed class WindowOwner : IWin32Window
        {
            internal WindowOwner(IntPtr hwnd) { Handle = hwnd; }
            public IntPtr Handle { get; private set; }
        }

        private string ButtonText(Item id, string text)
        {
            bool iconOnly = (compact && id != Item.Play && id != Item.Speed) || id == Item.Previous || id == Item.Next;
            return iconOnly ? null : text;
        }

        private int Px(int n) { return (int)Math.Round(n * scale); }

        private void Place(Item id, int x, int y, int width, int height)
        {
            controls[id].SetBounds(Px(x), Px(y), Px(x + width) - Px(x), Px(y + height) - Px(y));
        }

        private int Arrange(int width, bool fullscreen, bool seek, bool sidebar)
        {
            int w = Math.Max(1, (int)(width / scale));
            compact = w < 820;
            const int pad = 12, h = 36, gap = 5;
            int y = seek ? 48 : 8;
            SuspendLayout();
            foreach (var pair in controls)
            {
                bool transport = pair.Key == Item.Time || pair.Key == Item.Timeline || pair.Key == Item.Speed;
                pair.Value.Visible = transport ? seek : !fullscreen;
                if (pair.Value is Button b) b.Text = ButtonText(pair.Key, b.AccessibleName);
            }
            ((Button)controls[Item.Sidebar]).DefaultBack = sidebar ? Color.FromArgb(230, 244, 255) : (Color?)null;
            ((Button)controls[Item.Sidebar]).ForeColor = sidebar ? Color.FromArgb(9, 88, 217) : (Color?)null;
            if (seek)
            {
                int readout = Math.Min(178, w / 3);
                const int speedWidth = 66;
                Place(Item.Timeline, pad, 4, Math.Max(1, w - pad * 3 - readout - speedWidth), 36);
                Place(Item.Time, w - readout - pad - speedWidth, 1, readout, 42);
                Place(Item.Speed, w - speedWidth - pad + gap, 4, speedWidth - gap, 36);
            }
            if (!fullscreen)
            {
                int sideWidth = compact ? 38 : 116, openWidth = compact ? 38 : 104;
                int toolsWidth = compact ? 38 : 84;
                int center = Math.Max(pad + sideWidth + gap + openWidth + gap, (w - 198) / 2);
                Place(Item.Sidebar, pad, y, sideWidth, h);
                Place(Item.Open, pad + sideWidth + gap, y, openWidth, h);
                Place(Item.Previous, center, y, 38, h);
                Place(Item.Play, center + 42, y, 114, h);
                Place(Item.Next, center + 160, y, 38, h);
                Place(Item.Fullscreen, w - pad - 2 * toolsWidth - gap, y, toolsWidth, h);
                Place(Item.Keys, w - pad - toolsWidth, y, toolsWidth, h);
                Place(Item.Status, pad + 2, y + h + 3, Math.Max(1, w - 162), 24);
                Place(Item.Counter, w - 140, y + h + 3, 126, 24);
            }
            ResumeLayout(false);
            return Px(fullscreen ? (seek ? 44 : 0) : y + h + 30);
        }

        protected override void Dispose(bool disposing)
        {
            base.Dispose(disposing);
            if (disposing) { files.Dispose(); hints.Dispose(); chromeFont.Dispose(); timeFont.Dispose(); }
        }

        private sealed class ActionButton : Button
        {
            protected override AccessibleObject CreateAccessibilityInstance() { return new ActionAccess(this); }
            private sealed class ActionAccess : ControlAccessibleObject
            {
                private readonly ActionButton button;
                internal ActionAccess(ActionButton b) : base(b) { button = b; }
                public override string DefaultAction { get { return "按下"; } }
                public override void DoDefaultAction() { if (button.Enabled) button.PerformClick(); }
            }

            protected override void WndProc(ref Message m)
            {
                if (m.Msg == 0x100 && (Keys)(int)m.WParam == Keys.Enter) { PerformClick(); return; }
                base.WndProc(ref m);
            }
        }

        private sealed class SeekBar : AntdUI.Slider
        {
            internal IntPtr Owner;
            private bool updating, pressed;
            private const int Begin = 0x800a, Seek = Begin + 1, End = Begin + 2;

            internal void Display(int maximum, int value)
            {
                updating = true;
                try { MaxValue = Math.Max(1, maximum); Value = value; Enabled = maximum > 0; }
                finally { updating = false; }
            }

            protected override void OnValueChanged(int value)
            {
                base.OnValueChanged(value);
                if (!updating) Native.SendMessage(Owner, Seek, (IntPtr)value, IntPtr.Zero);
            }

            protected override void OnMouseDown(MouseEventArgs e)
            {
                if (e.Button != MouseButtons.Left) { base.OnMouseDown(e); return; }
                pressed = true;
                int before = Value;
                Native.SendMessage(Owner, Begin, IntPtr.Zero, IntPtr.Zero);
                base.OnMouseDown(e);
                if (before == Value) Native.SendMessage(Owner, Seek, (IntPtr)Value, IntPtr.Zero);
            }

            private void EndDrag()
            {
                if (!pressed) return;
                pressed = false;
                Native.SendMessage(Owner, End, IntPtr.Zero, IntPtr.Zero);
            }

            protected override void OnMouseUp(MouseEventArgs e) { base.OnMouseUp(e); EndDrag(); }
            protected override void OnMouseCaptureChanged(EventArgs e)
            {
                base.OnMouseCaptureChanged(e);
                if (!Capture) EndDrag();
            }

            protected override void WndProc(ref Message m)
            {
                if (m.Msg == 0x100)
                {
                    int target;
                    switch ((Keys)(int)m.WParam)
                    {
                        case Keys.Left: target = Value - 1; break;
                        case Keys.Right: target = Value + 1; break;
                        case Keys.PageUp: target = Value - Math.Max(1, MaxValue / 10); break;
                        case Keys.PageDown: target = Value + Math.Max(1, MaxValue / 10); break;
                        case Keys.Home: target = 0; break;
                        case Keys.End: target = MaxValue; break;
                        default: base.WndProc(ref m); return;
                    }
                    Native.SendMessage(Owner, Seek, (IntPtr)Math.Max(0, Math.Min(MaxValue, target)), IntPtr.Zero);
                    return;
                }
                base.WndProc(ref m);
            }
        }
    }
}
