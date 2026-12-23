param([Parameter(Mandatory = $true)][string]$InstallRoot)
$ErrorActionPreference = 'Stop'
$deployer = Join-Path ([IO.Path]::GetFullPath($InstallRoot)) 'WeaselDeployer.exe'

function Test-DeployerWritable {
  if (-not [IO.File]::Exists($deployer)) { return $true }
  try {
    $stream = [IO.File]::Open($deployer, 'Open', 'ReadWrite', 'None')
    $stream.Dispose()
    return $true
  } catch [IO.IOException] { return $false }
    catch [UnauthorizedAccessException] { return $false }
}

try {
  # Fixed updater exits immediately after launching setup.
  for ($i = 0; $i -lt 20; ++$i) {
    if (Test-DeployerWritable) { exit 0 }
    Start-Sleep -Milliseconds 100
  }

  # Older updater waits on its own installer. Terminate ONLY the exact
  # installer-originating updater, never normal settings/deploy/sync.
  $self = Get-CimInstance Win32_Process -Filter "ProcessId=$PID"
  $setup = Get-CimInstance Win32_Process -Filter "ProcessId=$($self.ParentProcessId)"
  if ($setup -and $setup.ExecutablePath -and
      [IO.Path]::GetFileName($setup.ExecutablePath) -match '^weasel-[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+(?:-[a-z0-9-]+)?-installer\.exe$') {
    $legacy = Get-CimInstance Win32_Process -Filter "ProcessId=$($setup.ParentProcessId)"
    $prefix = '^\s*(?:"' + [regex]::Escape($deployer) + '"|' +
      [regex]::Escape($deployer) + ')\s+/download-stable-update(?:\s|$)'
    if ($legacy -and $legacy.ExecutablePath -ieq $deployer -and
        $legacy.CommandLine -match $prefix -and
        $legacy.CreationDate -le $setup.CreationDate -and
        $setup.CreationDate -le $self.CreationDate) {
      $parent = Get-Process -Id $legacy.ProcessId -ErrorAction Stop
      $null = $parent.Handle
      if ($parent.Path -ieq $deployer -and
          [Math]::Abs(($parent.StartTime - $legacy.CreationDate).TotalSeconds) -lt 1) {
        $parent.Kill()
        $null = $parent.WaitForExit(5000)
      }
      $parent.Dispose()
    }
  }
  # Other locks: abort before modifying the installed version.
  for ($i = 0; $i -lt 30; ++$i) {
    if (Test-DeployerWritable) { exit 0 }
    Start-Sleep -Milliseconds 100
  }
  exit 1
} catch {
  if (Test-DeployerWritable) { exit 0 }
  exit 1
}
