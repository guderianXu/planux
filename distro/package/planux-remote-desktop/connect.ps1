# Use Microsoft's installed RDP control through a host-key-checked SSH tunnel.
param(
    [Parameter(Mandatory=$true)][ValidatePattern('^[a-z0-9_-]+$')][string]$Profile,
    [Parameter(Mandatory=$true)][ValidatePattern('^[a-z0-9_-]+@[a-zA-Z0-9.-]+$')][string]$Destination,
    [switch]$Check,
    [switch]$FullScreen,
    [switch]$NoClipboard,
    [switch]$NoAudio,
    [switch]$Microphone,
    [ValidateRange(4,120)][int]$CheckSeconds=6,
    [switch]$CheckResize
)
$ErrorActionPreference='Stop'
function Get-PlanuxRetryDelay([int]$Reason,[int]$Attempts,[bool]$Established,[bool]$Checking) {
    # Only retry the observed client protocol failure, never authentication
    # errors, sign-out, an intentional disconnect or an interrupted check.
    if ($Checking -or !$Established -or $Reason -ne 3334 -or $Attempts -ge 2) { return 0 }
    return 1500 * (1 + $Attempts)
}
# A shortcut launched from PowerShell 7 can inherit its incompatible module
# paths. Load the DPAPI cmdlet from the Windows PowerShell host itself.
Import-Module (Join-Path $PSHOME 'Modules\Microsoft.PowerShell.Security\Microsoft.PowerShell.Security.psd1')
# mstscax creates its own output thread. Set the process default before
# loading WinForms so that it uses the same pixels as the host UI thread.
Add-Type -TypeDefinition @'
public class PlanuxProcessDpi {
    [System.Runtime.InteropServices.DllImport("user32.dll", SetLastError=true)]
    public static extern bool SetProcessDpiAwarenessContext(System.IntPtr context);
}
'@
$processDpi=[PlanuxProcessDpi]::SetProcessDpiAwarenessContext([IntPtr](-4))
if (!$processDpi -and $Check) { Write-Warning 'The host already has a DPI policy. Checking actual RDP output dimensions.' }
Add-Type -AssemblyName System.Windows.Forms
Add-Type -TypeDefinition @'
using System.Windows.Forms;
using System.Runtime.InteropServices;
public class PlanuxRdpClient:AxHost {
    // IMsTscAxEvents::OnDisconnected belongs to this control, unlike the
    // machine-wide Windows log which also includes unrelated RDP sessions.
    private readonly System.Guid eventsId = new System.Guid("336d5562-efa8-482e-8cb3-c5c0fc7a7db6");
    private readonly System.Action<int> disconnected;
    public int Reason { get; private set; }
    public void ResetReason() { Reason = 0; }
    protected override void CreateSink() {
        base.CreateSink();
        ComEventsHelper.Combine(GetOcx(), eventsId, 4, disconnected);
    }
    protected override void DetachSink() {
        ComEventsHelper.Remove(GetOcx(), eventsId, 4, disconnected);
        base.DetachSink();
    }
    [System.Runtime.InteropServices.DllImport("user32.dll")]
    public static extern System.IntPtr SetThreadDpiAwarenessContext(System.IntPtr context);
    public PlanuxRdpClient():base("8B918B82-7985-4C24-89DF-C33AD2BBFBCD"){
        disconnected = delegate(int code) { Reason = code; };
    }
    public object Client { get {return GetOcx();} }
    // Diagnostic only. Control versions without this child class can
    // still connect, but must not report a verified one-to-one viewport.
    private delegate bool Visit(System.IntPtr hwnd, System.IntPtr param);
    [DllImport("user32.dll")] private static extern bool EnumChildWindows(System.IntPtr parent, Visit visit, System.IntPtr param);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] private static extern int GetClassName(System.IntPtr hwnd, System.Text.StringBuilder name, int count);
    [StructLayout(LayoutKind.Sequential)] private struct Rect { public int left, top, right, bottom; }
    [DllImport("user32.dll")] private static extern bool GetClientRect(System.IntPtr hwnd, out Rect rect);
    public string OutputSize() {
        string result = null;
        var name = new System.Text.StringBuilder(128);
        EnumChildWindows(Handle, delegate(System.IntPtr hwnd, System.IntPtr param) {
            Rect rect;
            if (GetClassName(hwnd, name, name.Capacity) > 0 && name.ToString() == "OPWindowClass" &&
                GetClientRect(hwnd, out rect)) {
                result = rect.right + "x" + rect.bottom;
                return false;
            }
            return true;
        }, System.IntPtr.Zero);
        return result;
    }
}
'@ -ReferencedAssemblies System.Windows.Forms
$tunnel=$null
$form=$null
$oldDpi=[IntPtr]::Zero
try {
    $secure=Get-Content -LiteralPath (Join-Path $PSScriptRoot "$Profile.dat") | ConvertTo-SecureString
    # Ask Winsock for an available port, excluding Hyper-V reserved ranges.
    $probe=[Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback,0)
    try {
        $probe.Start()
        $port=$probe.LocalEndpoint.Port
    } finally { $probe.Stop() }
    $arguments=@('-N','-o','BatchMode=yes','-o','StrictHostKeyChecking=yes','-o','ConnectTimeout=8',
        '-o','ExitOnForwardFailure=yes','-o','ServerAliveInterval=20','-L',"127.0.0.1:${port}:127.0.0.1:3389",$Destination)
    $tunnel=Start-Process -FilePath "$env:SystemRoot\System32\OpenSSH\ssh.exe" -ArgumentList $arguments -WindowStyle Hidden -PassThru
    $ready=$false
    for($i=0;$i -lt 16 -and !$tunnel.HasExited;$i++) {
        if (Get-NetTCPConnection -LocalAddress 127.0.0.1 -LocalPort $port -State Listen -OwningProcess $tunnel.Id -ErrorAction SilentlyContinue) {
            $ready=$true
            break
        }
        Start-Sleep -Milliseconds 250
    }
    if (!$ready -or $tunnel.HasExited) { throw 'Cannot verify SSH connection. Check network, host key and SSH login.' }
    # Both windowed and fullscreen ActiveX surfaces need physical pixels.
    # Otherwise Windows magnifies every glyph again at 150% / 200% DPI.
    $oldDpi=[PlanuxRdpClient]::SetThreadDpiAwarenessContext([IntPtr](-4))
    if ($FullScreen) {
        $area=[Windows.Forms.Screen]::PrimaryScreen.Bounds
        $width=[Math]::Min(4096,[Math]::Max(640,$area.Width -band (-4)))
        $height=[Math]::Min(2160,[Math]::Max(480,$area.Height))
    } else {
        $area=[Windows.Forms.Screen]::PrimaryScreen.WorkingArea
        $width=[Math]::Min(4096,[Math]::Max(640,($area.Width-64) -band (-4)))
        $height=[Math]::Min(2160,[Math]::Max(480,$area.Height-88))
    }
    # NLA stays enabled. The tunnel authenticates the endpoint; its private
    # loopback port does not match the server certificate's LAN address.
    $form=New-Object System.Windows.Forms.Form
    $form.Text="Planux RDP - $Profile"
    $form.StartPosition='Manual'
    $form.ClientSize=New-Object Drawing.Size($width,$height)
    $form.Location=New-Object Drawing.Point(($area.Left+[int](($area.Width-$form.Width)/2)),($area.Top+[int](($area.Height-$form.Height)/2)))
    if ($Check -and !$FullScreen) {
        $form.Opacity=0
        $form.ShowInTaskbar=$false
        $form.Location=New-Object Drawing.Point(-6000,-6000)
    }
    $ax=New-Object PlanuxRdpClient
    $ax.Dock='Fill'
    $form.Controls.Add($ax)
    $form.Show()
    $c=$ax.Client
    $c.Server='127.0.0.1'
    $c.AdvancedSettings2.RDPPort=$port
    $c.UserName=$Profile
    $c.DesktopWidth=$width
    $c.DesktopHeight=$height
    $c.ColorDepth=32
    $c.AdvancedSettings2.ClearTextPassword=[Net.NetworkCredential]::new('',$secure).Password
    $c.AdvancedSettings7.EnableCredSspSupport=$true
    $c.AdvancedSettings5.AuthenticationLevel=0
    $c.AdvancedSettings6.RedirectClipboard=!$NoClipboard
    $c.SecuredSettings2.AudioRedirectionMode=if ($NoAudio) { 2 } else { 0 }
    $c.AdvancedSettings7.AudioCaptureRedirectionMode=[bool]$Microphone
    $c.AdvancedSettings7.NetworkConnectionType=6
    $c.AdvancedSettings2.SmartSizing=$true
    $c.AdvancedSettings2.RedirectPrinters=$false
    $c.AdvancedSettings2.RedirectDrives=$false
    $c.AdvancedSettings2.RedirectSmartCards=$false
    $c.AdvancedSettings3.EnableAutoReconnect=$false
    if ($FullScreen) {
        $c.AdvancedSettings2.DisplayConnectionBar=$true
        $c.FullScreen=$true
    }
    $c.Connect()

    $connected=$false
    $verified=$false
    $attempts=0
    $pending=''
    $lastSize="${width}x${height}"
    $step=0
    while ($form.Visible -and !$tunnel.HasExited) {
        [Windows.Forms.Application]::DoEvents()
        if (!$form.Visible) { break }
        if ($c.Connected -eq 1) {
            if (!$connected) {
                $started=[datetime]::UtcNow
                $form.Text="Planux RDP - $Profile"
            }
            $connected=$true
            $elapsed=([datetime]::UtcNow-$started).TotalSeconds
            if ($CheckResize -and $step -eq 0 -and $elapsed -gt 3) {
                $form.ClientSize=New-Object Drawing.Size(960,540)
                $step=1
            } elseif ($CheckResize -and $step -eq 1 -and $elapsed -gt 6) {
                $form.ClientSize=New-Object Drawing.Size($width,$height)
                $step=2
            }
            if ($form.WindowState -ne 'Minimized' -and $elapsed -gt 1) {
                $area=if ($c.FullScreen) { [Windows.Forms.Screen]::FromControl($form).Bounds } else { $form.ClientRectangle }
                $w=[Math]::Min(4096,[Math]::Max(640,$area.Width -band (-4)))
                $h=[Math]::Min(2160,[Math]::Max(480,$area.Height))
                $size="${w}x${h}"
                if ($pending -ne $size) {
                    $pending=$size
                    $due=$elapsed+0.18
                } elseif ($lastSize -ne $pending -and $elapsed -ge $due) {
                    # Resize the remote surface to match the physical client area.
                    try {
                        $c.UpdateSessionDisplaySettings($w,$h,[int]($w*25.4/96),[int]($h*25.4/96),0,100,100)
                        $lastSize=$size
                        if ($Check) { Write-Output "Requested $size" }
                    } catch {
                        if ($Check) { Write-Warning $_.Exception.Message }
                        $due=$elapsed+2
                    }
                }
            }
            if ($Check -and $elapsed -gt $(if ($CheckResize) { [Math]::Max(10,$CheckSeconds) } else { $CheckSeconds })) {
                $actual=$ax.OutputSize()
                if (!$actual) { Write-Warning 'RDP output dimensions unavailable.' }
                elseif ($actual -ne $lastSize) { throw "RDP output $actual does not match the requested $lastSize." }
                else { Write-Output "Verified RDP output $actual" }
                Write-Output "Connected $width x $height"
                $verified=$true
                $c.Disconnect()
                break
            }
        }
        if ($c.Connected -eq 0) {
            $reason=$ax.Reason
            $delay=Get-PlanuxRetryDelay $reason $attempts $connected $Check
            if ($delay) {
                ++$attempts
                $form.Text="Planux RDP - reconnecting ($attempts/2)"
                $wait=[Diagnostics.Stopwatch]::StartNew()
                while ($wait.ElapsedMilliseconds -lt $delay -and $form.Visible -and !$tunnel.HasExited) {
                    [Windows.Forms.Application]::DoEvents()
                    Start-Sleep -Milliseconds 40
                }
                if (!$form.Visible -or $tunnel.HasExited) { break }
                $ax.ResetReason()
                $connected=$false
                $pending=''
                $lastSize="${width}x${height}"
                $c.AdvancedSettings2.ClearTextPassword=[Net.NetworkCredential]::new('',$secure).Password
                $c.Connect()
                continue
            }
            if ($reason -eq 3334 -or $Check) { throw "RDP disconnected (reason $reason, retries $attempts)." }
            if (!$connected) { throw 'RDP connection failed. Check the profile and whether this account is already connected.' }
            break
        }
        Start-Sleep -Milliseconds 16
    }
    if ($Check -and !$verified) { throw 'RDP connection ended before verification completed.' }
} catch {
    if ($Check) { throw }
    [void][Windows.Forms.MessageBox]::Show($_.Exception.Message,'Planux RDP')
} finally {
    if ($form) { $form.Dispose() }
    if ($oldDpi -ne [IntPtr]::Zero) { [void][PlanuxRdpClient]::SetThreadDpiAwarenessContext($oldDpi) }
    if ($tunnel -and !$tunnel.HasExited) { $tunnel.Kill() }
}
