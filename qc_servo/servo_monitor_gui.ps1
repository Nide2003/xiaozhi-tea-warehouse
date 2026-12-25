Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()

$logPath = 'D:\ESP project\xiaozhi-esp32-main\qc_servo\servo_monitor.log'
$portName = 'COM4'

$form = New-Object System.Windows.Forms.Form
$form.Text = "茶仓串口  $portName  115200"
$form.Size = New-Object System.Drawing.Size(940, 640)
$form.StartPosition = 'CenterScreen'
$form.BackColor = [System.Drawing.Color]::FromArgb(16, 16, 16)

$box = New-Object System.Windows.Forms.RichTextBox
$box.Dock = 'Fill'
$box.BackColor = [System.Drawing.Color]::FromArgb(8, 8, 8)
$box.ForeColor = [System.Drawing.Color]::FromArgb(120, 255, 150)
$box.Font = New-Object System.Drawing.Font('Consolas', 11)
$box.ReadOnly = $true
$box.BorderStyle = 'None'
$box.WordWrap = $true
$form.Controls.Add($box)

$status = New-Object System.Windows.Forms.Label
$status.Dock = 'Bottom'
$status.Height = 26
$status.Text = "  监视中 $portName  ·  关闭窗口即停止"
$status.ForeColor = [System.Drawing.Color]::FromArgb(170, 170, 170)
$status.Font = New-Object System.Drawing.Font('Microsoft YaHei UI', 9)
$form.Controls.Add($status)

$box.SelectionColor = [System.Drawing.Color]::FromArgb(120, 255, 150)
$box.AppendText("监听 $portName，波特率 115200`r`n")
$box.AppendText("设备运行日志，实时刷新`r`n`r`n")
$box.SelectionStart = $box.TextLength
$box.ScrollToCaret()

$sp = New-Object System.IO.Ports.SerialPort $portName, 115200, 'None', 8, 'One'
$sp.Encoding = [System.Text.Encoding]::UTF8
$sp.DtrEnable = $false
$sp.RtsEnable = $false
$sp.ReadTimeout = 500

try {
    $sp.Open()
} catch {
    $box.SelectionColor = [System.Drawing.Color]::Salmon
    $box.AppendText("打开串口失败：$($_.Exception.Message)`r`n请检查 USB 是否插好、串口是否被其他软件占用。`r`n")
}

$timer = New-Object System.Windows.Forms.Timer
$timer.Interval = 100
$timer.Add_Tick({
    if ($sp.IsOpen -and $sp.BytesToRead -gt 0) {
        try {
            $text = $sp.ReadExisting()
            if ($text.Length -gt 0) {
                $box.SelectionStart = $box.TextLength
                $box.SelectionColor = [System.Drawing.Color]::FromArgb(120, 255, 150)
                $box.AppendText($text)
                $box.SelectionStart = $box.TextLength
                $box.ScrollToCaret()
                [System.IO.File]::AppendAllText($logPath, $text, [System.Text.Encoding]::UTF8)
            }
        } catch {}
    }
})
$timer.Start()

$form.Add_FormClosed({
    $timer.Stop()
    if ($sp.IsOpen) { $sp.Close() }
    $sp.Dispose()
})

[void]$form.Show()
[System.Windows.Forms.Application]::Run($form)
