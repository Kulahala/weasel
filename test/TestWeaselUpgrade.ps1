param(
  [Parameter(Mandatory = $true)]
  [string]$Installer,
  [string]$PreviousInstaller
)

$ErrorActionPreference = 'Stop'

# This test installs software and changes language settings on a disposable runner.
if ($env:GITHUB_ACTIONS -ne 'true') {
  throw 'Run this test only on a disposable GitHub Actions runner.'
}

$tipWeasel = '0804:{A3F4CDED-B1E9-41EE-9CA6-7B4D0DE6CB0A}{3D02CAB6-2B8E-4781-BA20-1C9267529467}'
$tipPinyin = '0804:{81D4E9C9-1D3B-41BC-9E6C-4B40BF79E35E}{FA550B04-5AD7-411F-A5AC-CA038EC515D7}'
$registryPath = 'HKLM:\SOFTWARE\WOW6432Node\Rime\Weasel'

function Invoke-Setup([string]$Path, [string]$Arguments) {
  Write-Output ('Running: ' + $Path + ' ' + $Arguments)
  # Start-Process in Windows PowerShell appends a space to the argument string.
  $process = [Diagnostics.Process]::Start($Path, $Arguments)
  # Wait only for setup; the server it starts is expected to keep running.
  # Bundled rime-ice deployment during /S can take >90s on busy CI runners.
  if (-not $process.WaitForExit(240000)) {
    Write-Output '--- Running processes at setup timeout ---'
    Get-CimInstance Win32_Process |
      Where-Object { $_.Name -match 'weasel|regsvr32|powershell|pwsh' } |
      Select-Object ProcessId, ParentProcessId, Name, CommandLine |
      Format-Table -AutoSize | Out-String | Write-Output
    Get-ChildItem "$env:TEMP\rime.weasel" -ErrorAction SilentlyContinue |
      Sort-Object LastWriteTime -Descending |
      Select-Object -First 3 | ForEach-Object {
        Write-Output ("=== Tail of " + $_.Name + " ===")
        Get-Content $_.FullName -Tail 25 -ErrorAction SilentlyContinue | Out-String | Write-Output
      }
    $process.Kill()
    throw 'Setup timed out.'
  }
  if ($process.ExitCode -ne 0) {
    throw ('Setup failed with exit code ' + $process.ExitCode)
  }
  Write-Output 'Setup completed.'
}

function Get-LanguageState($languages = (Get-WinUserLanguageList)) {
  return ($languages | ForEach-Object {
      $_.LanguageTag + ':' + ($_.InputMethodTips -join ',')
    }) -join ';'
}

$senderShortcut = Join-Path ([Environment]::GetFolderPath(
  [Environment+SpecialFolder]::CommonPrograms)) '小狼毫更新.lnk'
$senderLocalServer = 'SOFTWARE\Classes\CLSID\{1E8FE4E6-2E33-40B9-A657-59C99C983FA8}\LocalServer32'

function Assert-NoUpdateToastSender {
  if (Test-Path -LiteralPath $senderShortcut) {
    throw 'Uninstall or previous installer left the notification sender shortcut.'
  }
  $views = @([Microsoft.Win32.RegistryView]::Registry32)
  if ([Environment]::Is64BitOperatingSystem) {
    $views += [Microsoft.Win32.RegistryView]::Registry64
  }
  foreach ($view in $views) {
    $key = [Microsoft.Win32.RegistryKey]::OpenBaseKey(
      [Microsoft.Win32.RegistryHive]::LocalMachine, $view)
    try {
      $child = $key.OpenSubKey($senderLocalServer)
      if ($null -ne $child) {
        $child.Dispose()
        throw "Uninstall left native notification COM registration ($view)."
      }
    } finally {
      $key.Dispose()
    }
  }
}

function Uninstall-WeaselPackage([string]$Directory) {
  # _?= waits for the real NSIS uninstall rather than the parent that
  # starts the temporary copy; the argument must be last and unquoted.
  Invoke-Setup (Join-Path $Directory 'uninstall.exe') ('/S _?=' + $Directory)
  Assert-NoUpdateToastSender
}

$originalLanguages = Get-WinUserLanguageList
$originalDisplayLanguage = Get-WinUILanguageOverride
$originalInputMethod = Get-WinDefaultInputMethodOverride

# HKCU\Software (outside Classes) is shared between registry views.
$updateKey = 'HKCU:\Software\Rime\Weasel\Updates'
$originalUpdate = Get-ItemProperty -LiteralPath $updateKey -ErrorAction SilentlyContinue
$originalValues = @{}
if ($null -ne $originalUpdate) {
  foreach ($name in @('CheckForUpdates', 'LastCheckTime')) {
    if ($null -ne $originalUpdate.PSObject.Properties[$name]) {
      $kind = (Get-Item -LiteralPath $updateKey).GetValueKind($name)
      $originalValues[$name] = @($originalUpdate.$name, $kind)
    }
  }
}

function Assert-UpdatePreference([string]$Expected) {
  $actual = Get-ItemPropertyValue -LiteralPath $updateKey -Name CheckForUpdates
  if ($actual -cne $Expected -or $actual -isnot [string]) {
    throw "Expected update preference '$Expected'; found '$actual'."
  }
}

try {
  $languages = New-WinUserLanguageList 'zh-CN'
  $languages.Add('en-US')
  Set-WinUserLanguageList $languages -Force
  $expectedLanguages = Get-WinUserLanguageList
  [void]$expectedLanguages[0].InputMethodTips.Add($tipWeasel)
  $expected = Get-LanguageState $expectedLanguages
  Remove-ItemProperty -LiteralPath $updateKey -Name CheckForUpdates -ErrorAction SilentlyContinue
  Invoke-Setup $Installer '/S'
  Assert-UpdatePreference '0'
  if ((Get-LanguageState) -ne $expected) {
    throw ('Installation changed other language settings. Expected: ' + $expected +
      '; actual: ' + (Get-LanguageState))
  }

  $installDirectory = (Get-ItemProperty $registryPath).WeaselRoot
  Assert-NoUpdateToastSender
  $publishedSymbols = Join-Path $installDirectory 'data\arrow_symbols.dict.yaml'
  $sourceSymbols = Join-Path $PSScriptRoot '..\presets\arrow_symbols.dict.yaml'
  if ((Get-FileHash -LiteralPath $publishedSymbols).Hash -ne
      (Get-FileHash -LiteralPath $sourceSymbols).Hash) {
    throw 'Installer symbol dictionary must match the public static preset.'
  }

  $setup = Join-Path $installDirectory 'WeaselSetup.exe'
  # /i must replace system DLLs even though the previous TSF install remains.
  Remove-ItemProperty $registryPath -Name WeaselRoot
  Invoke-Setup $setup '/i'
  Write-Output ('After reinstalling: ' + (Get-LanguageState))
  if ((Get-ItemProperty $registryPath).WeaselRoot -ne $installDirectory) {
    throw '/i skipped reinstalling the existing text service.'
  }

  # Check existing IMEs before removing Pinyin; removal disables its TSF profile.
  foreach ($tips in @(@($tipPinyin, $tipWeasel), @($tipWeasel))) {
    if ($tips.Count -eq 1) {
      # Use the same 32-bit host as WeaselSetup to change the test user's TIPs.
      $powershell = "$env:WINDIR\SysWOW64\WindowsPowerShell\v1.0\powershell.exe"
      $helper = Join-Path $installDirectory 'WeaselLanguageProfile.ps1'
      & $powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass `
        -File $helper -Tip $tipPinyin -Uninstall
      if ($LASTEXITCODE -ne 0) {
        throw 'Removing Pinyin from the test user failed.'
      }
    }
    $expected = Get-LanguageState
    $configured = Get-WinUserLanguageList
    if (($configured[0].InputMethodTips -join ',') -ne ($tips -join ',')) {
      throw ('The test input methods were not configured. Expected: ' +
        ($tips -join ',') + '; actual: ' + (Get-LanguageState))
    }
    $displayLanguage = Get-WinUILanguageOverride
    $inputMethod = Get-WinDefaultInputMethodOverride

    $preference = if ($tips.Count -eq 1) { '0' } else { '1' }
    # Avoid a real outbound check while testing the installer preference.
    New-ItemProperty -LiteralPath $updateKey -Name LastCheckTime -PropertyType String -Force `
      -Value ([DateTimeOffset]::UtcNow.ToUnixTimeSeconds().ToString()) | Out-Null
    Set-ItemProperty -LiteralPath $updateKey -Name CheckForUpdates -Value $preference
    Invoke-Setup $Installer '/S'
    Assert-UpdatePreference $preference

    Assert-NoUpdateToastSender

    if ((Get-LanguageState) -ne $expected) {
      throw ('Upgrade changed input methods. Before: ' + $expected +
        '; after: ' + (Get-LanguageState))
    }
    if ((Get-WinUILanguageOverride).Name -ne $displayLanguage.Name) {
      throw 'Upgrade changed the display language override.'
    }
    if ((Get-WinDefaultInputMethodOverride).InputMethodTip -ne $inputMethod.InputMethodTip) {
      throw 'Upgrade changed the default input method override.'
    }
  }

  $relocated = Join-Path $env:RUNNER_TEMP 'weasel-toast-reinstall'
  $beforeRelocation = $installDirectory
  Invoke-Setup $Installer ('/S /D=' + $relocated)
  $installDirectory = (Get-ItemProperty $registryPath).WeaselRoot
  if (!(Split-Path -Parent $installDirectory).Equals(
      $relocated, [StringComparison]::OrdinalIgnoreCase) -or
      (Test-Path -LiteralPath (Join-Path $beforeRelocation 'WeaselDeployer.exe'))) {
    throw 'Relocated upgrade retained the old deployment or ignored the new path.'
  }
  Assert-NoUpdateToastSender
  $setup = Join-Path $installDirectory 'WeaselSetup.exe'

  # Shared IMM files must survive upgrades for accounts that have not migrated.
  $layoutPath = 'HKLM:\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\E0FE0804'
  $otherLayoutPath = 'HKLM:\SYSTEM\CurrentControlSet\Control\Keyboard Layouts\E0FD0804'
  $preloadPath = 'HKCU:\Keyboard Layout\Preload'
  $substitutesPath = 'HKCU:\Keyboard Layout\Substitutes'
  $files = @("$env:WINDIR\System32\weasel.ime", "$env:WINDIR\SysWOW64\weasel.ime")
  foreach ($action in @('upgrade', 'uninstall')) {
    $createdPaths = @()
    $createdValues = @()
    try {
      foreach ($path in @($layoutPath, $otherLayoutPath) + $files) {
        if (Test-Path -LiteralPath $path) {
          throw ('A legacy test fixture already exists: ' + $path)
        }
      }
      New-Item -Path $layoutPath -Force | Out-Null
      $createdPaths += $layoutPath
      New-ItemProperty -LiteralPath $layoutPath -Name 'Ime File' -Value 'weasel.ime' | Out-Null
      New-Item -Path $otherLayoutPath -Force | Out-Null
      $createdPaths += $otherLayoutPath
      New-ItemProperty -LiteralPath $otherLayoutPath -Name 'Ime File' -Value 'other.ime' | Out-Null
      foreach ($file in $files) {
        Set-Content -LiteralPath $file -Value 'Legacy cleanup test'
        $createdPaths += $file
      }
      if (-not (Test-Path $substitutesPath)) {
        New-Item -Path $substitutesPath | Out-Null
      }
      if ((Get-Item $substitutesPath).GetValueNames() -contains 'DFFE0804') {
        throw 'The legacy test alias already exists.'
      }
      New-ItemProperty -LiteralPath $substitutesPath -Name 'DFFE0804' -Value 'E0FE0804' | Out-Null
      $createdValues += ,@($substitutesPath, 'DFFE0804')
      $preload = Get-Item $preloadPath
      $last = ($preload.GetValueNames() | Where-Object { $_ -match '^[1-9][0-9]*$' } |
        ForEach-Object { [int]$_ } | Measure-Object -Maximum).Maximum
      foreach ($id in @('E0FE0804', 'DFFE0804')) {
        $last++
        New-ItemProperty -LiteralPath $preloadPath -Name "$last" -Value $id | Out-Null
        $createdValues += ,@($preloadPath, "$last")
      }

      if ($action -eq 'upgrade') {
        Invoke-Setup $Installer '/S'
        if ((Get-LanguageState) -ne $expected) {
          throw 'Legacy cleanup changed the existing TSF input methods.'
        }
      } else {
        Invoke-Setup $setup '/u'
        $remainingTips = @(Get-WinUserLanguageList | ForEach-Object { $_.InputMethodTips })
        if ($remainingTips -icontains $tipWeasel) {
          throw 'Uninstall left the Weasel input method enabled.'
        }
      }
      foreach ($path in @($layoutPath) + $files) {
        if ((Test-Path -LiteralPath $path) -ne ($action -eq 'upgrade')) {
          throw ('Unexpected shared legacy resource after ' + $action + ': ' + $path)
        }
      }
      if ((Get-Item $otherLayoutPath).GetValue('Ime File') -ne 'other.ime') {
        throw 'Legacy cleanup removed another input method.'
      }
      if ((Get-Item $substitutesPath).GetValue('DFFE0804')) {
        throw 'Legacy cleanup left a keyboard layout alias.'
      }
      $preload = Get-Item $preloadPath
      if (@($preload.GetValueNames() | ForEach-Object { $preload.GetValue($_) } |
          Where-Object { $_ -in @('E0FE0804', 'DFFE0804') }).Count) {
        throw 'Legacy cleanup left a preloaded keyboard layout.'
      }
    } finally {
      foreach ($value in $createdValues) {
        $key = Get-Item -LiteralPath $value[0] -ErrorAction SilentlyContinue
        if ($key -and $key.GetValue($value[1]) -in @('E0FE0804', 'DFFE0804')) {
          Remove-ItemProperty -LiteralPath $value[0] -Name $value[1]
        }
      }
      foreach ($path in $createdPaths) {
        if (Test-Path -LiteralPath $path) {
          Remove-Item -LiteralPath $path -Force
        }
      }
    }
  }

  Uninstall-WeaselPackage $installDirectory

  if ($PreviousInstaller) {
    Assert-NoUpdateToastSender
    Invoke-Setup $PreviousInstaller '/S'
    Assert-NoUpdateToastSender

    $oldInstall = (Get-ItemProperty $registryPath).WeaselRoot
    $profile = (Get-ItemProperty -LiteralPath 'HKCU:\Software\Rime\Weasel' -ErrorAction SilentlyContinue).RimeUserDir
    if (!$profile) { $profile = Join-Path $env:APPDATA 'Rime' }
    New-Item -ItemType Directory -Path $profile -Force | Out-Null
    $sentinel = Join-Path $profile 'weasel-upgrade-private-sentinel.txt'
    if (Test-Path -LiteralPath $sentinel) { throw 'Unexpected pre-existing test profile sentinel.' }
    Set-Content -LiteralPath $sentinel -Encoding UTF8 -Value 'Synthetic private phrase, must survive update'
    $sentinelHash = (Get-FileHash -LiteralPath $sentinel).Hash
    $beforeUpgrade = Get-LanguageState
    try {
      Invoke-Setup $Installer '/S'
      $samePath = (Get-ItemProperty $registryPath).WeaselRoot
      if (!(Split-Path -Parent $samePath).Equals((Split-Path -Parent $oldInstall), [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Previous-stable upgrade unexpectedly changed install root.'
      }
      if ((Get-LanguageState) -ne $beforeUpgrade -or (Get-FileHash -LiteralPath $sentinel).Hash -ne $sentinelHash) {
        throw 'Previous-stable upgrade did not preserve language state or synthetic private data.'
      }
      Assert-NoUpdateToastSender
    } finally {
      Remove-Item -LiteralPath $sentinel -Force
    }

    $destination = Join-Path $env:RUNNER_TEMP 'weasel-toast-moved'
    Invoke-Setup $Installer ('/S /D=' + $destination)
    $movedDirectory = (Get-ItemProperty $registryPath).WeaselRoot
    if (!(Split-Path -Parent $movedDirectory).Equals(
        $destination, [StringComparison]::OrdinalIgnoreCase)) {
      throw 'The upgrade did not use the alternate install directory.'
    }
    Assert-NoUpdateToastSender
    Uninstall-WeaselPackage $movedDirectory
  }

} finally {
  foreach ($name in @('CheckForUpdates', 'LastCheckTime')) {
    if ($originalValues.ContainsKey($name)) {
      New-Item -Path $updateKey -Force | Out-Null
      New-ItemProperty -LiteralPath $updateKey -Name $name -Force `
        -Value $originalValues[$name][0] -PropertyType $originalValues[$name][1] | Out-Null
    } else {
      Remove-ItemProperty -LiteralPath $updateKey -Name $name -ErrorAction SilentlyContinue
    }
  }
  Set-WinUserLanguageList $originalLanguages -Force
  if ($null -eq $originalDisplayLanguage) {
    Set-WinUILanguageOverride
  } else {
    Set-WinUILanguageOverride -Language $originalDisplayLanguage
  }
  if ($null -eq $originalInputMethod) {
    Set-WinDefaultInputMethodOverride
  } else {
    Set-WinDefaultInputMethodOverride -InputTip $originalInputMethod.InputMethodTip
  }
}

Write-Output 'Weasel upgrade preserved language settings and shared IMM resources; uninstall cleaned them.'
