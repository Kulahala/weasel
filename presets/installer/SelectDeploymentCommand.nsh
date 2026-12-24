!ifndef WEASEL_SELECT_DEPLOYMENT_COMMAND
!define WEASEL_SELECT_DEPLOYMENT_COMMAND
!include LogicLib.nsh

!macro SelectDeploymentCommand AlreadyInstalled Command
  StrCpy ${Command} "/install"
  ${If} ${AlreadyInstalled} == "1"
  ${OrIf} ${Silent}
    StrCpy ${Command} "/deploy"
  ${EndIf}
!macroend

!endif
