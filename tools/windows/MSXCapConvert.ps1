# MSX VDP Capture: AVI -> MP4 변환기 (윈도우 PowerShell 5.1 이상, ffmpeg.exe 필요)
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()
$ProgressPreference = 'SilentlyContinue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path

Add-Type -TypeDefinition @"
using System;
using System.Diagnostics;
using System.Globalization;
using System.Text;

public class FfRun {
    Process p;
    StringBuilder err = new StringBuilder();
    object lk = new object();
    public double Seconds;

    public static string Probe(string exe, string file) {
        ProcessStartInfo psi = new ProcessStartInfo(exe, "-hide_banner -i \"" + file + "\"");
        psi.UseShellExecute = false;
        psi.CreateNoWindow = true;
        psi.RedirectStandardError = true;
        psi.RedirectStandardOutput = true;
        using (Process q = Process.Start(psi)) {
            q.StandardOutput.ReadToEnd();
            string s = q.StandardError.ReadToEnd();
            q.WaitForExit();
            return s;
        }
    }

    public void Start(string exe, string args) {
        ProcessStartInfo psi = new ProcessStartInfo(exe, args);
        psi.UseShellExecute = false;
        psi.CreateNoWindow = true;
        psi.RedirectStandardError = true;
        psi.RedirectStandardOutput = true;
        p = new Process();
        p.StartInfo = psi;
        p.OutputDataReceived += delegate(object s, DataReceivedEventArgs e) {
            if (e.Data != null && e.Data.StartsWith("out_time=")) {
                TimeSpan ts;
                if (TimeSpan.TryParse(e.Data.Substring(9), CultureInfo.InvariantCulture, out ts))
                    Seconds = ts.TotalSeconds;
            }
        };
        p.ErrorDataReceived += delegate(object s, DataReceivedEventArgs e) {
            if (e.Data != null) lock (lk) { err.AppendLine(e.Data); }
        };
        p.Start();
        p.BeginOutputReadLine();
        p.BeginErrorReadLine();
    }
    public bool Done { get { return p.HasExited; } }
    public int ExitCode { get { p.WaitForExit(); return p.ExitCode; } }
    public string Err { get { lock (lk) { return err.ToString(); } } }
    public void Kill() { try { if (!p.HasExited) p.Kill(); } catch (Exception) { } }
}
"@

function Find-Ffmpeg {
    $c = Join-Path $here 'ffmpeg.exe'
    if (Test-Path -LiteralPath $c) { return $c }
    $cmd = Get-Command ffmpeg.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}
$script:ffmpeg = Find-Ffmpeg
$script:queue = New-Object System.Collections.ArrayList
$script:run = $null
$script:cur = $null
$script:dur = 0.0
$script:total = 0
$script:done = 0
$script:cancel = $false

# ---- 화면 ----
$form = New-Object System.Windows.Forms.Form
$form.Text = 'MSX VDP Capture - AVI를 MP4로 변환'
$form.ClientSize = New-Object System.Drawing.Size(640, 500)
$form.StartPosition = 'CenterScreen'
$form.Font = New-Object System.Drawing.Font('Malgun Gothic', 9)

$lbl = New-Object System.Windows.Forms.Label
$lbl.Text = 'AVI 파일을 아래로 끌어다 놓거나 [파일 추가]를 누르세요.'
$lbl.Location = '12,10'; $lbl.Size = '616,20'
$form.Controls.Add($lbl)

$list = New-Object System.Windows.Forms.ListBox
$list.Location = '12,34'; $list.Size = '616,150'
$list.SelectionMode = 'MultiExtended'
$list.HorizontalScrollbar = $true
$list.AllowDrop = $true
$form.Controls.Add($list)

$btnAdd = New-Object System.Windows.Forms.Button
$btnAdd.Text = '파일 추가...'; $btnAdd.Location = '12,192'; $btnAdd.Size = '100,28'
$form.Controls.Add($btnAdd)
$btnDel = New-Object System.Windows.Forms.Button
$btnDel.Text = '선택 지우기'; $btnDel.Location = '120,192'; $btnDel.Size = '100,28'
$form.Controls.Add($btnDel)

$l1 = New-Object System.Windows.Forms.Label
$l1.Text = '크기'; $l1.Location = '12,236'; $l1.Size = '60,22'
$form.Controls.Add($l1)
$cbSize = New-Object System.Windows.Forms.ComboBox
$cbSize.DropDownStyle = 'DropDownList'
$cbSize.Location = '76,232'; $cbSize.Size = '330,24'
[void]$cbSize.Items.AddRange(@('1024 x 848 (도트 4배, 권장)', '512 x 424 (도트 2배)', '원본 크기 (256 x 212)'))
$cbSize.SelectedIndex = 0
$form.Controls.Add($cbSize)

$l2 = New-Object System.Windows.Forms.Label
$l2.Text = '화질'; $l2.Location = '12,268'; $l2.Size = '60,22'
$form.Controls.Add($l2)
$cbQ = New-Object System.Windows.Forms.ComboBox
$cbQ.DropDownStyle = 'DropDownList'
$cbQ.Location = '76,264'; $cbQ.Size = '330,24'
[void]$cbQ.Items.AddRange(@('높음 (용량 큼)', '보통', '낮음 (용량 작음)'))
$cbQ.SelectedIndex = 1
$form.Controls.Add($cbQ)

$lblFf = New-Object System.Windows.Forms.Label
$lblFf.Location = '12,300'; $lblFf.Size = '616,20'
$form.Controls.Add($lblFf)
$btnFf = New-Object System.Windows.Forms.Button
$btnFf.Text = 'ffmpeg 내려받기'; $btnFf.Location = '12,324'; $btnFf.Size = '130,28'
$form.Controls.Add($btnFf)

$btnGo = New-Object System.Windows.Forms.Button
$btnGo.Text = '변환 시작'; $btnGo.Location = '430,324'; $btnGo.Size = '100,28'
$form.Controls.Add($btnGo)
$btnStop = New-Object System.Windows.Forms.Button
$btnStop.Text = '중지'; $btnStop.Location = '538,324'; $btnStop.Size = '90,28'
$btnStop.Enabled = $false
$form.Controls.Add($btnStop)

$bar = New-Object System.Windows.Forms.ProgressBar
$bar.Location = '12,362'; $bar.Size = '616,20'; $bar.Maximum = 1000
$form.Controls.Add($bar)
$status = New-Object System.Windows.Forms.Label
$status.Location = '12,386'; $status.Size = '616,20'
$form.Controls.Add($status)
$log = New-Object System.Windows.Forms.TextBox
$log.Location = '12,410'; $log.Size = '616,80'
$log.Multiline = $true; $log.ReadOnly = $true; $log.ScrollBars = 'Vertical'
$form.Controls.Add($log)

function Write-Log([string]$t) { $log.AppendText($t + "`r`n") }

function Update-FfLabel {
    if ($script:ffmpeg) { $lblFf.Text = 'ffmpeg: ' + $script:ffmpeg; $btnFf.Enabled = $false }
    else { $lblFf.Text = 'ffmpeg.exe를 찾지 못했습니다. 이 폴더에 넣거나 [ffmpeg 내려받기]를 누르세요.'; $btnFf.Enabled = $true }
}
Update-FfLabel

function Add-Files($paths) {
    foreach ($p in $paths) {
        if ($p -and ($p -match '\.avi$') -and -not $list.Items.Contains($p)) { [void]$list.Items.Add($p) }
    }
}
$list.Add_DragEnter({ if ($_.Data.GetDataPresent([System.Windows.Forms.DataFormats]::FileDrop)) { $_.Effect = 'Copy' } })
$list.Add_DragDrop({ Add-Files ($_.Data.GetData([System.Windows.Forms.DataFormats]::FileDrop)) })
$btnAdd.Add_Click({
    $d = New-Object System.Windows.Forms.OpenFileDialog
    $d.Filter = 'MSX VDP Capture AVI (*.avi)|*.avi|모든 파일|*.*'
    $d.Multiselect = $true
    if ($d.ShowDialog() -eq 'OK') { Add-Files $d.FileNames }
})
$btnDel.Add_Click({
    $sel = @($list.SelectedItems)
    foreach ($s in $sel) { $list.Items.Remove($s) }
})

$btnFf.Add_Click({
    $r = [System.Windows.Forms.MessageBox]::Show(
        "ffmpeg 윈도우용(gyan.dev, 약 80MB)을 내려받아 이 폴더에 넣습니다.`r`n인터넷에 연결되어 있어야 합니다. 계속할까요?",
        'ffmpeg 내려받기', 'YesNo', 'Question')
    if ($r -ne 'Yes') { return }
    $btnFf.Enabled = $false; $btnGo.Enabled = $false
    $tmp = Join-Path ([System.IO.Path]::GetTempPath()) ('msxcap_ffmpeg_' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $tmp | Out-Null
    try {
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        $zip = Join-Path $tmp 'ffmpeg.zip'
        $status.Text = 'ffmpeg 내려받는 중... (잠시 걸립니다)'
        [System.Windows.Forms.Application]::DoEvents()
        Invoke-WebRequest -UseBasicParsing -Uri 'https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip' -OutFile $zip
        $status.Text = '압축 푸는 중...'
        [System.Windows.Forms.Application]::DoEvents()
        Expand-Archive -LiteralPath $zip -DestinationPath $tmp -Force
        $exe = Get-ChildItem -Path $tmp -Recurse -Filter ffmpeg.exe | Select-Object -First 1
        if (-not $exe) { throw 'ffmpeg.exe가 압축 파일에 없습니다.' }
        Copy-Item -LiteralPath $exe.FullName -Destination (Join-Path $here 'ffmpeg.exe') -Force
        $script:ffmpeg = Find-Ffmpeg
        Write-Log 'ffmpeg 준비 완료.'
        $status.Text = ''
    } catch {
        Write-Log ('내려받기 실패: ' + $_.Exception.Message)
        $status.Text = '내려받기 실패'
    } finally {
        Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
        $btnGo.Enabled = $true
        Update-FfLabel
    }
})

function Get-OutPath([string]$in) {
    $dir = Split-Path -Parent $in
    $base = [System.IO.Path]::GetFileNameWithoutExtension($in)
    $out = Join-Path $dir ($base + '.mp4')
    $n = 1
    while (Test-Path -LiteralPath $out) { $out = Join-Path $dir ($base + '_' + $n + '.mp4'); $n++ }
    return $out
}

function Start-Next {
    if ($script:cancel -or $script:queue.Count -eq 0) { Finish-All; return }
    $in = [string]$script:queue[0]
    $script:queue.RemoveAt(0)
    $script:cur = $in
    $info = [FfRun]::Probe($script:ffmpeg, $in)
    $script:dur = 0.0
    if ($info -match 'Duration:\s*(\d+):(\d+):(\d+(\.\d+)?)') {
        $script:dur = [int]$Matches[1] * 3600 + [int]$Matches[2] * 60 + [double]::Parse($Matches[3], [Globalization.CultureInfo]::InvariantCulture)
    }
    $w = 256; $h = 212
    if ($info -match 'Video:.*?(\d{2,4})x(\d{2,4})') { $w = [int]$Matches[1]; $h = [int]$Matches[2] }
    switch ($cbSize.SelectedIndex) {
        0 { if (($w -eq 256 -or $w -eq 512) -and $h -eq 212) { $ow = 1024; $oh = 848 } else { $ow = $w * 4; $oh = $h * 4 } }
        1 { if (($w -eq 256 -or $w -eq 512) -and $h -eq 212) { $ow = 512; $oh = 424 } else { $ow = $w * 2; $oh = $h * 2 } }
        default { $ow = $w; $oh = $h }
    }
    $crf = @(14, 20, 26)[$cbQ.SelectedIndex]
    $out = Get-OutPath $in
    $vf = "scale=${ow}:${oh}:flags=neighbor,setsar=1"
    $ffArgs = "-hide_banner -loglevel error -y -i `"$in`" -vf `"$vf`" -c:v libx264 -crf $crf -pix_fmt yuv420p " +
            "-c:a aac -b:a 192k -ar 48000 -movflags +faststart -progress pipe:1 -nostats `"$out`""
    Write-Log ('변환: ' + [System.IO.Path]::GetFileName($in) + ' -> ' + [System.IO.Path]::GetFileName($out))
    $script:out = $out
    $script:run = New-Object FfRun
    try { $script:run.Start($script:ffmpeg, $ffArgs) }
    catch { Write-Log ('ffmpeg를 실행하지 못했습니다: ' + $_.Exception.Message); $script:run = $null; $script:done++; Start-Next; return }
    $status.Text = ('(' + ($script:done + 1) + '/' + $script:total + ') ' + [System.IO.Path]::GetFileName($in))
    $timer.Start()
}

function Finish-All {
    $timer.Stop()
    $btnGo.Enabled = $true; $btnStop.Enabled = $false; $btnAdd.Enabled = $true; $btnDel.Enabled = $true
    $bar.Value = 0
    if ($script:cancel) { $status.Text = '중지했습니다.' } else { $status.Text = '모두 끝났습니다.' }
}

$timer = New-Object System.Windows.Forms.Timer
$timer.Interval = 300
$timer.Add_Tick({
    if (-not $script:run) { return }
    if ($script:dur -gt 0) {
        $f = [Math]::Min(1.0, $script:run.Seconds / $script:dur)
        $bar.Value = [int](1000 * ($script:done + $f) / $script:total)
    }
    if ($script:run.Done) {
        $code = $script:run.ExitCode
        if ($code -eq 0 -and -not $script:cancel) { Write-Log ('  완료: ' + $script:out) }
        else {
            $e = $script:run.Err.Trim()
            if ($script:cancel) { Write-Log '  중지됨' } else { Write-Log ('  실패 (코드 ' + $code + '): ' + $e) }
            Remove-Item -LiteralPath $script:out -Force -ErrorAction SilentlyContinue
        }
        $script:run = $null
        $script:done++
        $timer.Stop()
        Start-Next
    }
})

$btnGo.Add_Click({
    if (-not $script:ffmpeg) { [void][System.Windows.Forms.MessageBox]::Show('ffmpeg.exe가 필요합니다. [ffmpeg 내려받기]를 누르세요.'); return }
    if ($list.Items.Count -eq 0) { [void][System.Windows.Forms.MessageBox]::Show('변환할 AVI 파일을 추가하세요.'); return }
    $script:queue.Clear()
    foreach ($i in $list.Items) { [void]$script:queue.Add([string]$i) }
    $script:total = $script:queue.Count
    $script:done = 0
    $script:cancel = $false
    $btnGo.Enabled = $false; $btnStop.Enabled = $true; $btnAdd.Enabled = $false; $btnDel.Enabled = $false
    Start-Next
})
$btnStop.Add_Click({
    $script:cancel = $true
    if ($script:run) { $script:run.Kill() }
})
$form.Add_FormClosing({ if ($script:run) { $script:run.Kill() } })

if ($args.Count -gt 0) { Add-Files $args }
[void]$form.ShowDialog()
