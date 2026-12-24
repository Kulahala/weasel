Unicode true
Name "Weasel deployment mode regression"
OutFile "deployment-mode.exe"
RequestExecutionLevel user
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
FunctionEnd

Section
  !insertmacro SelectDeploymentCommand $IsUpgrade $R2
  FileOpen $3 "$EXEDIR\deployment.txt" w
  IfErrors failed
  FileWrite $3 "$R2"
  FileClose $3
  SetErrorLevel 0
  Goto done
failed:
  SetErrorLevel 1
done:
SectionEnd
