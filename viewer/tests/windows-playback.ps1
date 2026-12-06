$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing @'
using System;
using System.Drawing;
using System.Runtime.InteropServices;
public static class SeekMouse {
    [DllImport("user32.dll")]
    static extern IntPtr SendMessage(IntPtr hwnd, uint msg, IntPtr w, IntPtr l);
    public static void Drag(IntPtr slider, int width, int from, int to) {
        int y = 12 << 16;
        SendMessage(slider, 0x201, (IntPtr)1, (IntPtr)(y | (width * from / 100)));
        SendMessage(slider, 0x200, (IntPtr)1, (IntPtr)(y | (width * to / 100)));
        SendMessage(slider, 0x202, IntPtr.Zero, (IntPtr)(y | (width * to / 100)));
    }
    [DllImport("user32.dll")] public static extern bool MoveWindow(IntPtr h,int x,int y,int w,int height,bool paint);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]
    static extern IntPtr FindWindowEx(IntPtr parent,IntPtr after,string cls,string text);
    [DllImport("user32.dll")] static extern bool GetClientRect(IntPtr window,out Rectangle rect);
    [DllImport("user32.dll")] static extern bool ClientToScreen(IntPtr window,ref Point p);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    static Rectangle PreviewBounds(IntPtr window) {
        IntPtr child=IntPtr.Zero;
        do { child=FindWindowEx(window,child,"ShikuangPhotoCanvas",null); }
        while(child!=IntPtr.Zero && !IsWindowVisible(child));
        Rectangle r; var origin=new Point();
        if(child==IntPtr.Zero || !GetClientRect(child,out r) || !ClientToScreen(child,ref origin))
            throw new Exception("无法定位封面");
        return new Rectangle(origin,r.Size);
    }
    public static Bitmap Cover(IntPtr window) {
        var rect=PreviewBounds(window);
        var image=new Bitmap(rect.Width,rect.Height);
        using(var g=Graphics.FromImage(image)) g.CopyFromScreen(rect.Location,Point.Empty,image.Size);
        return image;
    }
    public static void CheckRecordingForFlashes(IntPtr window) {
        // The sidebar at (12%,64%) of this 1026x693 recording is white in all 76 frames.
        var rect=PreviewBounds(window);
        double scale=Math.Min(rect.Width/1026.0,rect.Height/693.0);
        int x=rect.Left+(int)((rect.Width-1026*scale)/2+123*scale);
        int y=rect.Top+(int)((rect.Height-693*scale)/2+443*scale);
        using(var sample=new Bitmap(1,1))
        using(var g=Graphics.FromImage(sample)) {
            var clock=System.Diagnostics.Stopwatch.StartNew();
            while(clock.ElapsedMilliseconds<5300) {
                g.CopyFromScreen(x,y,0,0,sample.Size);
                var pixel=sample.GetPixel(0,0);
                if(pixel.R+pixel.G+pixel.B<150)
                    throw new Exception("动图换帧时，固定白色区域出现黑闪。");
                System.Threading.Thread.Sleep(2);
            }
        }
    }
    public static void CompareCovers(Bitmap reference,Bitmap actual) {
        if(reference.Size!=actual.Size) throw new Exception("全屏封面尺寸不一致");
        int changed=0, detail=0, total=0;
        for(int y=3;y<reference.Height;y+=11) for(int x=3;x<reference.Width;x+=11) {
            var a=reference.GetPixel(x,y); var b=actual.GetPixel(x,y);
            if(a.R+a.G+a.B>100) ++detail;
            if(Math.Abs(a.R-b.R)+Math.Abs(a.G-b.G)+Math.Abs(a.B-b.B)>15) ++changed;
            ++total;
        }
        if(detail<total/100 || changed>total/1000) throw new Exception("全屏预览与原始封面不符");
    }
    public static void Command(IntPtr window,int id) { SendMessage(window,0x111,(IntPtr)id,IntPtr.Zero); }
    [DllImport("user32.dll")] public static extern IntPtr GetMenu(IntPtr window);
    [DllImport("user32.dll")] public static extern IntPtr GetSubMenu(IntPtr menu,int index);
    [DllImport("user32.dll")] public static extern int GetMenuItemID(IntPtr menu,int index);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hwnd,uint msg,IntPtr w,IntPtr l);
}
'@
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$fixtures = Join-Path ([IO.Path]::GetTempPath()) ('ShikuangViewerTests-' + [Guid]::NewGuid())
$null = [IO.Directory]::CreateDirectory($fixtures)
$sample = Join-Path $fixtures '照片2.jpg'
Copy-Item (Join-Path $root 'input_test\IMG_20261205_202006.jpg') $sample
Copy-Item (Join-Path $root 'input_test\IMG_20261205_201540.jpg') (Join-Path $fixtures '照片1.jpg')
Copy-Item (Join-Path $root 'input_test\mmexport1792047656096.mp4') (Join-Path $fixtures '照片10.mp4')
$still = New-Object Drawing.Bitmap 32,24
try { $still.Save((Join-Path $fixtures '照片11.png'),[Drawing.Imaging.ImageFormat]::Png) } finally { $still.Dispose() }
[IO.File]::WriteAllText((Join-Path $fixtures 'ignore.txt'),'test')
$null = [IO.Directory]::CreateDirectory((Join-Path $fixtures 'subfolder'))
$shell = New-Object -ComObject WScript.Shell
$app = Start-Process (Join-Path $root 'dist\ShikuangViewer.exe') -ArgumentList ('"' + $sample + '"') -PassThru

function Wait-Control([string]$name) {
    $deadline = [DateTime]::UtcNow.AddSeconds(15)
    $match = if ($name -eq '播放进度') {
        [Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::ControlTypeProperty,
                                                   [Windows.Automation.ControlType]::Slider)
    } else {
        [Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::NameProperty, $name)
    }
    do {
        $app.Refresh()
        if ($app.HasExited) { throw '播放器提前退出。' }
        if ($app.MainWindowHandle -ne [IntPtr]::Zero) {
            $window = [Windows.Automation.AutomationElement]::FromHandle($app.MainWindowHandle)
            $element = $window.FindFirst([Windows.Automation.TreeScope]::Descendants, $match)
            if ($element -and $element.Current.IsEnabled) { return $element }
        }
        Start-Sleep -Milliseconds 80
    } while ([DateTime]::UtcNow -lt $deadline)
    throw "等待控件超时：$name"
}

function Invoke-Button([string]$name) {
    $button = Wait-Control $name
    $pattern = $null
    if ($button.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern, [ref]$pattern)) {
        $pattern.Invoke()
    } else {
        $button.GetCurrentPattern([Windows.Automation.LegacyIAccessiblePattern]::Pattern).DoDefaultAction()
    }
}

function Get-Frame([int]$total = 92) {
    $window = [Windows.Automation.AutomationElement]::FromHandle($app.MainWindowHandle)
    $texts = $window.FindAll([Windows.Automation.TreeScope]::Descendants,
        [Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::ControlTypeProperty,
                                                   [Windows.Automation.ControlType]::Text))
    foreach ($text in $texts) {
        if ($text.Current.Name -match "第 (\d+) / $total 帧") { return [int]$Matches[1] }
    }
    throw '无法读取实况进度条的当前帧。'
}

function Wait-Frame([int]$first, [int]$last) {
    $deadline = [DateTime]::UtcNow.AddSeconds(3)
    do {
        $frame = Get-Frame
        if ($frame -ge $first -and $frame -le $last) { return $frame }
        Start-Sleep -Milliseconds 40
    } while ([DateTime]::UtcNow -lt $deadline)
    throw "实况进度应在第 $first 至 $last 帧，实际停在第 $frame 帧。"
}

try {
    Wait-Control '2 / 4' | Out-Null
    $assembly = [Reflection.Assembly]::Load([IO.File]::ReadAllBytes((Join-Path $root 'dist\ShikuangViewer.exe')))
    foreach ($name in 'AntdUI.dll', 'ViewerCore.dll') {
        if ($assembly.GetManifestResourceNames() -notcontains $name) { throw "单文件 EXE 缺少 $name。" }
    }
    if (!$shell.AppActivate($app.Id)) { throw '无法激活测试窗口。' }
    $mainMenu = [SeekMouse]::GetMenu($app.MainWindowHandle)
    $settings = [SeekMouse]::GetSubMenu($mainMenu,3)
    $help = [SeekMouse]::GetSubMenu($mainMenu,4)
    if ([SeekMouse]::GetMenuItemID($settings,1) -ne 117) { throw '设置菜单缺少默认程序入口。' }
    $aboutId = [SeekMouse]::GetMenuItemID($help,0)
    if ($aboutId -ne 118) { throw '帮助菜单缺少关于入口。' }
    [void][SeekMouse]::PostMessage($app.MainWindowHandle,0x111,[IntPtr]$aboutId,[IntPtr]::Zero)
    $aboutTitle = [Windows.Automation.PropertyCondition]::new(
        [Windows.Automation.AutomationElement]::NameProperty,'关于实况照片灯箱')
    $processIdCondition = [Windows.Automation.PropertyCondition]::new(
        [Windows.Automation.AutomationElement]::ProcessIdProperty,$app.Id)
    $deadline = [DateTime]::UtcNow.AddSeconds(5)
    do {
        $about = [Windows.Automation.AutomationElement]::RootElement.FindFirst(
            [Windows.Automation.TreeScope]::Children,[Windows.Automation.AndCondition]::new($aboutTitle,$processIdCondition))
        if ($about) { break }
        Start-Sleep -Milliseconds 60
    } while ([DateTime]::UtcNow -lt $deadline)
    if (!$about) { throw '关于窗口未打开。' }
    foreach ($credit in '@Kequans','live-photo-box','Codex') {
        $condition = [Windows.Automation.PropertyCondition]::new(
            [Windows.Automation.AutomationElement]::NameProperty,$credit)
        if (!$about.FindFirst([Windows.Automation.TreeScope]::Descendants,$condition)) { throw "缺少署名 $credit" }
    }
    $shell.SendKeys('{ESC}')
    Wait-Control '实况照片 · 空格播放' | Out-Null
    [void][SeekMouse]::MoveWindow($app.MainWindowHandle,40,40,640,480,$true)
    $shell.SendKeys('{F11}')
    Start-Sleep -Milliseconds 400
    $reference = [SeekMouse]::Cover($app.MainWindowHandle)
    try {
        $shell.SendKeys('{F11}')
        Wait-Control '播放 LIVE' | Out-Null
        $shell.SendKeys('r')
        Wait-Control '重播实况' | Out-Null
        $shell.SendKeys('{F11}')
        Start-Sleep -Milliseconds 400
        $actual = [SeekMouse]::Cover($app.MainWindowHandle)
        try { [SeekMouse]::CompareCovers($reference,$actual) } finally { $actual.Dispose() }
        $shell.SendKeys('{F11}')
        $shell.SendKeys('{LEFT}')
        Wait-Control '1 / 4' | Out-Null
        $shell.SendKeys('{RIGHT}')
        Wait-Control '2 / 4' | Out-Null
    } finally { $reference.Dispose() }
    # Open the modal with an actual key so an Invoke call cannot wait on its own dialog.
    (Wait-Control '快捷键').SetFocus()
    $shell.SendKeys('{ENTER}')
    $modalName = [Windows.Automation.PropertyCondition]::new(
        [Windows.Automation.AutomationElement]::NameProperty, '快捷键')
    $modalPid = [Windows.Automation.PropertyCondition]::new(
        [Windows.Automation.AutomationElement]::ProcessIdProperty, $app.Id)
    $matchModal = [Windows.Automation.AndCondition]::new($modalName, $modalPid)
    $deadline = [DateTime]::UtcNow.AddSeconds(5)
    do {
        $dialog = [Windows.Automation.AutomationElement]::RootElement.FindFirst(
            [Windows.Automation.TreeScope]::Children, $matchModal)
        if ($dialog) { break }
        Start-Sleep -Milliseconds 50
    } while ([DateTime]::UtcNow -lt $deadline)
    if (!$dialog) { throw '快捷键窗口未打开。' }
    $shell.SendKeys('{ESC}')
    Invoke-Button '缩略图'
    Wait-Control '照片10.mp4' | Out-Null
    Wait-Control '照片11.png' | Out-Null
    Wait-Control '实况照片 · 空格播放' | Out-Null
    if (!$shell.AppActivate($app.Id)) { throw '无法激活测试窗口。' }
    $shell.SendKeys(' ')
    Wait-Control '暂停实况' | Out-Null
    Start-Sleep -Milliseconds 500
    $shell.SendKeys(' ')
    Wait-Control '继续播放' | Out-Null
    $paused = Get-Frame
    Start-Sleep -Milliseconds 220
    if ($paused -le 1 -or (Get-Frame) -ne $paused) { throw '暂停后未停在当前帧。' }
    $newPhoto = Join-Path $fixtures '照片0.png'
    $newVideo = Join-Path $fixtures '照片12.mp4'
    Copy-Item (Join-Path $fixtures '照片11.png') $newPhoto
    Copy-Item (Join-Path $fixtures '照片10.mp4') $newVideo
    $shell.SendKeys('^r')
    Wait-Control '3 / 6' | Out-Null
    Wait-Control '照片0.png' | Out-Null
    Wait-Control '照片12.mp4' | Out-Null
    Wait-Control '继续播放' | Out-Null
    if ((Get-Frame) -ne $paused) { throw '刷新索引改变了暂停帧。' }
    Remove-Item -LiteralPath $newPhoto,$newVideo
    $viewMenu = [SeekMouse]::GetSubMenu($mainMenu,2)
    # Reacquire the handle after fullscreen restored the menu.
    $refreshId = [SeekMouse]::GetMenuItemID($viewMenu,4)
    if ($refreshId -ne 120) { throw '浏览菜单缺少刷新目录索引。' }
    [SeekMouse]::Command($app.MainWindowHandle,$refreshId)
    Wait-Control '2 / 4' | Out-Null
    if ((Get-Frame) -ne $paused) { throw '菜单刷新改变了暂停帧。' }
    [SeekMouse]::Command($app.MainWindowHandle,204) # 1.5×
    Wait-Control '1.5×' | Out-Null
    if ((Get-Frame) -ne $paused) { throw '暂停时调速改变了当前帧。' }
    [SeekMouse]::Command($app.MainWindowHandle,202) # 1×
    Wait-Control '1×' | Out-Null
    $slider = Wait-Control '播放进度'
    $handle = [IntPtr]$slider.Current.NativeWindowHandle
    $width = [int]$slider.Current.BoundingRectangle.Width
    [SeekMouse]::Drag($handle, $width, 20, 55)
    $paused = Wait-Frame 47 54
    Start-Sleep -Milliseconds 220
    if ((Get-Frame) -ne $paused) { throw '在暂停状态拖动后发生了自动播放。' }
    $shell.SendKeys(' ')
    Wait-Control '暂停实况' | Out-Null
    if ((Get-Frame) -lt $paused) { throw '继续播放后发生倒退。' }
    [SeekMouse]::Drag($handle, $width, 55, 15)
    Wait-Frame 8 25 | Out-Null
    Wait-Control '重播实况' | Out-Null
    $slider.SetFocus()
    $shell.SendKeys('{HOME}')
    Wait-Control '继续播放' | Out-Null
    $shell.SendKeys('{RIGHT 12}')
    Wait-Frame 13 13 | Out-Null
    $shell.SendKeys('{END}')
    Wait-Frame 92 92 | Out-Null
    $shell.SendKeys('r')
    Wait-Control '暂停实况' | Out-Null
    if ((Get-Frame) -ge 92) { throw 'R 未从头播放。' }
    $shell.SendKeys('{DOWN}')
    Wait-Control '3 / 4' | Out-Null
    Wait-Control '暂停视频' | Out-Null
    $shell.SendKeys(' ')
    Wait-Control '继续播放' | Out-Null
    $shell.SendKeys(' ')
    Wait-Control '暂停视频' | Out-Null
    Invoke-Button '下一项'
    Wait-Control '4 / 4' | Out-Null
    Wait-Control '静态照片' | Out-Null
    Invoke-Button '收起缩略图'
    $shell.SendKeys('{LEFT}')
    Wait-Control '3 / 4' | Out-Null
    $shell.SendKeys('{LEFT}')
    Wait-Control '2 / 4' | Out-Null
    Wait-Control '实况照片 · 空格播放' | Out-Null
    $sampleGif = Join-Path $root 'input_test\WinShun_20261206_122546_815.gif'
    if (Test-Path -LiteralPath $sampleGif) {
        Copy-Item -LiteralPath $sampleGif -Destination (Join-Path $fixtures '照片3.gif')
        $shell.SendKeys('^r')
        Wait-Control '2 / 5' | Out-Null
        $shell.SendKeys('{DOWN}')
        Wait-Control '暂停动图' | Out-Null
        [SeekMouse]::CheckRecordingForFlashes($app.MainWindowHandle)
        Start-Sleep -Milliseconds 400
        $shell.SendKeys(' ')
        Wait-Control '继续播放' | Out-Null
        $frame = Get-Frame 76
        Start-Sleep -Milliseconds 250
        if ($frame -le 1 -or (Get-Frame 76) -ne $frame) { throw 'GIF 未推进或暂停后帧号改变。' }
        (Wait-Control '播放进度').SetFocus()
        $shell.SendKeys('{END}')
        Start-Sleep -Milliseconds 120
        if ((Get-Frame 76) -ne 76) { throw 'GIF 未定位到最后一帧。' }
        $shell.SendKeys('r')
        Wait-Control '暂停动图' | Out-Null
        if ((Get-Frame 76) -eq 76) { throw 'GIF 未从头重播。' }
    }
    # Three-frame fixtures from test_animation.py exercise the actual Windows decoder and renderer.
    $animations = [ordered]@{
        '局部帧.png' = 'iVBORw0KGgoAAAANSUhEUgAAAAQAAAABCAYAAAD5PA/NAAAACGFjVEwAAAADAAAAAiDj2+wAAAAaZmNUTAAAAAAAAAAEAAAAAQAAAAAAAAAAAAEABQAAb6n6VwAAAA9JREFUeJxj+M/A8B8ZAwBDzQf5XxD8XAAAABpmY1RMAAAAAQAAAAIAAAABAAAAAQAAAAAAAQAFAgHtuZZEAAAAEmZkQVQAAAACeJxjYGD43wDCAAsBAv9IOKe2AAAAGmZjVEwAAAADAAAAAQAAAAEAAAADAAAAAAABAAUAAL4kKNEAAAARZmRBVAAAAAR4nGNg+M/wHwAEAQH/miWiKgAAAABJRU5ErkJggg=='
        '局部帧.webp' = 'UklGRrQAAABXRUJQVlA4WAoAAAASAAAAAwAAAAAAQU5JTQYAAAAAAAAAAABBTk1GKAAAAAAAAAAAAAMAAAAAAMgAAAJWUDhMDwAAAC8DAAAABxD9j/4HIqL/AQBBTk1GKAAAAAEAAAAAAAEAAAAAAMgAAAFWUDhMDwAAAC8BAAAQBxDR/wIGIqL/AQBBTk1GKAAAAAAAAAAAAAAAAAAAAMgAAAJWUDhMDwAAAC8AAAAAB9D/iP4HIqL/AQA='
    }
    foreach ($name in $animations.Keys) {
        $null = $app.CloseMainWindow()
        if (!$app.WaitForExit(3000)) { throw '前一个窗口未关闭。' }
        $app.Dispose()
        $path = Join-Path $fixtures $name
        [IO.File]::WriteAllBytes($path,[Convert]::FromBase64String($animations[$name]))
        $app = Start-Process (Join-Path $root 'dist\ShikuangViewer.exe') -ArgumentList ('"' + $path + '"') -PassThru
        $seek = Wait-Control '播放进度'
        if (!$shell.AppActivate($app.Id)) { throw '无法激活动图窗口。' }
        if ($name.EndsWith('.png')) { Wait-Control '重播动图' | Out-Null }
        else { $shell.SendKeys(' '); Wait-Control '继续播放' | Out-Null }
        $seek.SetFocus()
        $shell.SendKeys('{HOME}')
        Start-Sleep -Milliseconds 180
        if ((Get-Frame 3) -ne 1) { throw "$name 未定位到首帧" }
        $first = [SeekMouse]::Cover($app.MainWindowHandle)
        try {
            $shell.SendKeys('{END}')
            Start-Sleep -Milliseconds 180
            if ((Get-Frame 3) -ne 3) { throw "$name 未定位到末帧" }
            $last = [SeekMouse]::Cover($app.MainWindowHandle)
            try {
                $fraction = if ($name.EndsWith('.png')) { 0.875 } else { 0.125 }
                $x = [int]($first.Width * $fraction)
                $y = [int]($first.Height / 2)
                $a = $first.GetPixel($x,$y)
                $b = $last.GetPixel($x,$y)
                if ($a.R -lt 150 -or $a.R -le $a.G -or $b.G -lt 150 -or $b.G -le $b.R) {
                    throw "$name 帧号更新，但绘制的像素与样片不符"
                }
            } finally { $last.Dispose() }
        } finally { $first.Dispose() }
    }
    Write-Output '播放器桌面交互回归通过。'
} finally {
    if (!$app.HasExited) {
        $null = $app.CloseMainWindow()
        if (!$app.WaitForExit(3000)) { $app.Kill() }
    }
    $app.Dispose()
    Remove-Item -LiteralPath $fixtures -Recurse -Force
}
