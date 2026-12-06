// SPDX-License-Identifier: GPL-3.0-only
using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows.Forms;
using AntdUI;

namespace ShikuangViewer
{
    internal sealed class ThumbnailList : VirtualPanel
    {
        [StructLayout(LayoutKind.Sequential)]
        private struct Entry { public IntPtr Path; public int Type; }
        private static readonly int entrySize = Marshal.SizeOf(typeof(Entry));
        private readonly Queue<Row> cachedImages = new Queue<Row>();
        private readonly Font badgeFont = new Font("Segoe UI", 8F, FontStyle.Bold);
        private IntPtr host;
        private int selected = -1;
        private const int SelectMessage = 0x800d, RequestThumbnail = 0x800e;

        internal ThumbnailList()
        {
            BackColor = Color.White;
            AccessibleName = "目录缩略图";
            AccessibleRole = AccessibleRole.List;
            TabStop = true;
            Gap = 0;
            AlignContent = TAlignContent.Start;
            JustifyContent = TJustifyContent.Start;
            ItemClick += (s, e) => { if (e.Button == MouseButtons.Left) Activate(((Row)e.Item).Index); };
        }

        internal void Attach(IntPtr owner)
        {
            host = owner;
            Native.SetParent(Handle, owner);
        }

        internal void SetFolder(IntPtr entries, int count, int index)
        {
            PauseLayout = true;
            while (cachedImages.Count > 0) cachedImages.Dequeue().DropImage();
            Items.Clear();
            for (int i = 0; i < count; i++)
            {
                var e = (Entry)Marshal.PtrToStructure(IntPtr.Add(entries, checked(i * entrySize)), typeof(Entry));
                Items.Add(new Row(i, Path.GetFileName(Marshal.PtrToStringUni(e.Path)), e.Type == 3));
            }
            PauseLayout = false;
            ScrollBar.ValueY = 0;
            SelectRow(index);
        }

        private void Activate(int index)
        {
            Focus();
            Native.SendMessage(host, SelectMessage, (IntPtr)index, IntPtr.Zero);
        }

        internal void SelectRow(int index)
        {
            selected = index;
            RevealSelection();
            Invalidate();
        }

        private void RevealSelection()
        {
            if (selected < 0 || selected >= Items.Count || Height == 0) return;
            Rectangle r = Items[selected].RECT;
            if (r.Top < ScrollBar.ValueY) ScrollBar.ValueY = r.Top;
            else if (r.Bottom > ScrollBar.ValueY + Height) ScrollBar.ValueY = r.Bottom - Height;
        }

        protected override void OnSizeChanged(EventArgs e)
        {
            base.OnSizeChanged(e);
            if (IsHandleCreated) RevealSelection();
        }

        internal void SetThumbnail(int index, IntPtr bitmap, bool live)
        {
            if (index < 0 || index >= Items.Count) return;
            var row = (Row)Items[index];
            row.Live = live;
            row.Loaded = true;
            if (bitmap == IntPtr.Zero) return;
            try { row.Image = Image.FromHbitmap(bitmap); }
            catch (ArgumentException) { return; }
            if (cachedImages.Count >= 96) cachedImages.Dequeue().DropImage();
            cachedImages.Enqueue(row);
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing)
            {
                while (cachedImages.Count > 0) cachedImages.Dequeue().DropImage();
                badgeFont.Dispose();
            }
            base.Dispose(disposing);
        }

        private sealed class Row : VirtualItem
        {
            internal readonly int Index;
            internal readonly string Name;
            internal readonly bool Video;
            internal bool Live, Loaded;
            internal Image Image;
            internal Row(int index, string name, bool video) { Index = index; Name = name; Video = video; }
            internal void DropImage() { Image?.Dispose(); Image = null; Loaded = false; }
            public override Size Size(Canvas g, VirtualPanelArgs e)
            {
                return new Size(Math.Max(1, e.Panel.Width - (int)(10 * g.Dpi)), (int)(76 * g.Dpi));
            }

            public override void Paint(Canvas g, VirtualPanelArgs e)
            {
                var list = (ThumbnailList)e.Panel;
                if (!Loaded) Native.SendMessage(list.host, RequestThumbnail, (IntPtr)Index, IntPtr.Zero);
                float dpi = g.Dpi;
                int p = (int)(6 * dpi);
                var row = Rectangle.Inflate(e.Rect, -p, -p / 2);
                if (list.selected == Index || Hover)
                    using (var path = row.RoundPath(p))
                        g.Fill(list.selected == Index ? Color.FromArgb(230, 244, 255) : Color.FromArgb(245, 247, 250), path);
                var preview = new Rectangle(row.X + p, row.Y + p, (int)(83 * dpi), row.Height - 2 * p);
                using (var path = preview.RoundPath(p)) g.Fill(Color.FromArgb(36, 42, 52), path);
                if (Image != null) g.Image(preview, Image, TFit.Contain);
                else if (Loaded) g.String("无预览", list.Font, Color.White, preview);
                if (Video || Live)
                {
                    var tag = new Rectangle(preview.Left + 2, preview.Bottom - (int)(18 * dpi),
                        (int)(33 * dpi), (int)(16 * dpi));
                    using (var path = tag.RoundPath(3 * dpi)) g.Fill(Color.FromArgb(210, 15, 20, 30), path);
                    g.String(Live ? "LIVE" : "MP4", list.badgeFont, Color.White, tag);
                }
                int x = preview.Right + 2 * p;
                g.String(Name, list.Font, Color.FromArgb(31, 38, 51),
                    new Rectangle(x, row.Top, Math.Max(1, row.Right - x - p), row.Height),
                    FormatFlags.Left | FormatFlags.VerticalCenter | FormatFlags.NoWrapEllipsis);
            }
        }

        protected override AccessibleObject CreateAccessibilityInstance() { return new ListAccess(this); }
        private sealed class ListAccess : ControlAccessibleObject
        {
            private readonly ThumbnailList list;
            internal ListAccess(ThumbnailList list) : base(list) { this.list = list; }
            public override int GetChildCount() { return list.Items.Count; }
            public override AccessibleObject GetChild(int i)
            {
                return i >= 0 && i < list.Items.Count ? new RowAccess(list, (Row)list.Items[i]) : null;
            }
        }
        private sealed class RowAccess : AccessibleObject
        {
            private readonly ThumbnailList list;
            private readonly Row row;
            internal RowAccess(ThumbnailList list, Row row) { this.list = list; this.row = row; }
            public override string Name { get { return row.Name; } }
            public override AccessibleRole Role { get { return AccessibleRole.ListItem; } }
            public override AccessibleObject Parent { get { return list.AccessibilityObject; } }
            public override Rectangle Bounds
            {
                get { var r = row.RECT; r.Offset(0, -list.ScrollBar.ValueY); return list.RectangleToScreen(r); }
            }
            public override AccessibleStates State { get { return AccessibleStates.Selectable |
                (list.selected == row.Index ? AccessibleStates.Selected : AccessibleStates.None); } }
            public override string DefaultAction { get { return "打开"; } }
            public override void DoDefaultAction()
            {
                if (row.Index < list.Items.Count && list.Items[row.Index] == row) list.Activate(row.Index);
            }
        }
    }
}
