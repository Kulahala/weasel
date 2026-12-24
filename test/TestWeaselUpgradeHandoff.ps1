param([Parameter(Mandatory=$true)][string]$MakeNsis)
$ErrorActionPreference='Stop'
$lab=Join-Path ([Environment]::GetFolderPath('UserProfile')) ('weasel handoff test '+[guid]::NewGuid())
New-Item -ItemType Directory -Path $lab | Out-Null
Copy-Item "$PSScriptRoot\upgrade-handoff\*.nsi" -Destination $lab
Copy-Item -LiteralPath "$PSScriptRoot\..\presets\installer\Verify-UpgradeHandoff.ps1" -Destination $lab
Copy-Item -LiteralPath "$PSScriptRoot\..\presets\installer\SelectDeploymentCommand.nsh" -Destination $lab
function Compile([string]$Name) {
  & $MakeNsis /V2 $Name
  if ($LASTEXITCODE) { throw "NSIS compile failed: $Name" }
}
function Start-Fixture([string]$File,[string]$Arguments) {
  Start-Process -FilePath $File -ArgumentList $Arguments -WorkingDirectory (Split-Path -Parent $File) -WindowStyle Hidden -PassThru
}
function Wait-Result([string]$Path) {
  for($i=0;$i -lt 125 -and !(Test-Path "$Path\passed.txt") -and !(Test-Path "$Path\blocked.txt");$i++){Start-Sleep -Milliseconds 200}
}
function Assert-Replaced([string]$Folder) {
  if (!(Test-Path "$Folder\passed.txt") -or (Get-Content -LiteralPath "$Folder\WeaselDeployer.exe" -Raw) -ne 'replacement') {
    throw "Fixture did not replace file: $Folder"
  }
}
Push-Location $lab
try {
  Compile deployment-mode.nsi
  foreach ($mode in @(
      @{name='fresh-interactive'; args='/S /INTERACTIVE /FRESH'; expected='/install'},
      @{name='upgrade-interactive'; args='/S /INTERACTIVE /UPGRADE'; expected='/deploy'},
      @{name='fresh-silent'; args='/S /FRESH'; expected='/deploy'},
      @{name='upgrade-silent'; args='/S /UPGRADE'; expected='/deploy'})) {
    $dir = New-Item -ItemType Directory $mode.name
    Copy-Item -LiteralPath "$lab\deployment-mode.exe" -Destination $dir.FullName
    $p = Start-Fixture "$($dir.FullName)\deployment-mode.exe" $mode.args
    try {
      if (!$p.WaitForExit(30000)) {
        throw "Deployment fixture timed out: $($mode.name)"
      }
      if ($p.ExitCode -ne 0) {
        throw "Deployment fixture returned $($p.ExitCode): $($mode.name)"
      }
      $output = Join-Path $dir.FullName 'deployment.txt'
      if (!(Test-Path -LiteralPath $output)) {
        throw "Deployment fixture wrote no result: $($mode.name)"
      }
      $actual = Get-Content -LiteralPath $output -Raw
      if ($actual -cne $mode.expected) {
        throw "Wrong deployment command ($($mode.name)): $actual, expected $($mode.expected)"
      }
      "PASS deployment mode: $($mode.name) -> $actual"
    } finally {
      if (!$p.HasExited) { $p.Kill() }
    }
  }
  Compile child.nsi
  Compile legacy.nsi
  foreach($case in 'unlocked','old','unrelated','async'){
    $d=New-Item -ItemType Directory $case
    Copy-Item -LiteralPath "$lab\WeaselDeployer.exe","$lab\weasel-0.17.9.0-fixture-installer.exe" -Destination $d.FullName
  }
  Compile hold.nsi
  Copy-Item -LiteralPath "$lab\WeaselDeployer.exe" -Destination "$lab\unrelated\WeaselDeployer.exe" -Force
  Compile async.nsi
  Copy-Item -LiteralPath "$lab\WeaselDeployer.exe" -Destination "$lab\async\WeaselDeployer.exe" -Force
  $p=Start-Fixture "$lab\unlocked\weasel-0.17.9.0-fixture-installer.exe" '/S'
  if (!$p.WaitForExit(30000) -or $p.ExitCode -ne 0) {throw 'unlocked fixture failed'}
  Assert-Replaced "$lab\unlocked"
  'PASS unlocked'
  $p=Start-Fixture "$lab\old\WeaselDeployer.exe" '/download-stable-update'
  try {
    Wait-Result "$lab\old"
    $p.Refresh()
    if (!$p.HasExited) {throw 'Legacy parent still running'}
    Assert-Replaced "$lab\old"
    'PASS legacy: only installer-originating updater released'
  } finally {if(!$p.HasExited){$p.Kill()}}
  $hash=(Get-FileHash -LiteralPath "$lab\unrelated\WeaselDeployer.exe").Hash
  $p=Start-Fixture "$lab\unrelated\WeaselDeployer.exe" '/deploy'
  try {
    Start-Sleep -Milliseconds 300
    $q=Start-Fixture "$lab\unrelated\weasel-0.17.9.0-fixture-installer.exe" '/S'
    if (!$q.WaitForExit(30000)) {throw 'Unrelated fixture timed out'}
    $p.Refresh()
    if($p.HasExited -or $q.ExitCode -ne 1 -or !(Test-Path "$lab\unrelated\blocked.txt") -or (Test-Path "$lab\unrelated\passed.txt") -or (Get-FileHash -LiteralPath "$lab\unrelated\WeaselDeployer.exe").Hash -ne $hash){throw 'Unrelated process or file affected'}
    'PASS unrelated: installer aborts before replacement'
  } finally {if(!$p.HasExited){$p.Kill()}}
  $p=Start-Fixture "$lab\async\WeaselDeployer.exe" '/download-stable-update'
  Wait-Result "$lab\async"
  $p.Refresh()
  if (!$p.HasExited) {throw 'Async updater still running'}
  Assert-Replaced "$lab\async"
  'PASS async: installer replaces file after updater exits'
} finally {Pop-Location}
"Fixture results: $lab"
