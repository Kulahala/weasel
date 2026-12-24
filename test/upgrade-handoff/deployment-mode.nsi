Unicode true
Name "Weasel deployment mode regression"
OutFile "deployment-mode.exe"
RequestExecutionLevel user
SilentInstall silent
!include FileFunc.nsh
!include "SelectDeploymentCommand.nsh"
Var IsUpgrade

Function .onInit
  StrCpy $IsUpgrade "0"
  ${GetParameters} $R0
  ClearErrors
  ${GetOptions} $R0 "/UPGRADE" $R1
  IfErrors +2
  StrCpy $IsUpgrade "1"
  ; The runner launches every case silently, then exercises the real NSIS
  ; silent flag in .onInit. Exit before any installer window is created.
  ClearErrors
  ${GetOptions} $R0 "/INTERACTIVE" $R1
  IfErrors +2
  SetSilent normal
  !insertmacro SelectDeploymentCommand $IsUpgrade $R2
  FileOpen $3 "$EXEDIR\deployment.txt" w
  IfErrors failed
  FileWrite $3 "$R2"
  FileClose $3
  SetErrorLevel 0
  Quit
failed:
  SetErrorLevel 1
  Quit
FunctionEnd

Section
SectionEnd
