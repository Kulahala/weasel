Unicode true
Name "Weasel isolated upgrade handoff fixture"
OutFile "weasel-0.17.9.0-fixture-installer.exe"
RequestExecutionLevel user
SilentInstall silent
Section
  InitPluginsDir
  SetOutPath $PLUGINSDIR
  File "Verify-UpgradeHandoff.ps1"
  ClearErrors
  ExecWait '"$SYSDIR\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$PLUGINSDIR\Verify-UpgradeHandoff.ps1" -InstallRoot "$EXEDIR"' $0
  IfErrors failed
  StrCmp $0 0 ready failed
ready:
  ClearErrors
  Delete "$EXEDIR\WeaselDeployer.exe"
  IfErrors failed
  FileOpen $1 "$EXEDIR\WeaselDeployer.exe" w
  IfErrors failed
  FileWrite $1 "replacement"
  FileClose $1
  FileOpen $1 "$EXEDIR\passed.txt" w
  FileWrite $1 "preflight allowed write"
  FileClose $1
  SetErrorLevel 0
  Goto done
failed:
  FileOpen $1 "$EXEDIR\blocked.txt" w
  FileWrite $1 "preflight stopped before replacement"
  FileClose $1
  SetErrorLevel 1
done:
SectionEnd