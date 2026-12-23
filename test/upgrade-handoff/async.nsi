Unicode true
Name "Weasel isolated updater fixture"
OutFile "WeaselDeployer.exe"
RequestExecutionLevel user
SilentInstall silent
Section
  Exec '"$EXEDIR\weasel-0.17.9.0-fixture-installer.exe" /S'
SectionEnd
