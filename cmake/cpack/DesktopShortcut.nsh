; "Create a Desktop shortcut" on the finish page, borrowing the readme checkbox.
; CPack's own shortcut box only appears alongside its PATH options.

!ifndef DESKTOP_SHORTCUT_NSH
!define DESKTOP_SHORTCUT_NSH

!define MUI_FINISHPAGE_SHOWREADME ""
!define MUI_FINISHPAGE_SHOWREADME_TEXT "Create a Desktop shortcut"
!define MUI_FINISHPAGE_SHOWREADME_FUNCTION CreateDesktopShortcut

Function CreateDesktopShortcut
  CreateShortCut "$DESKTOP\CedarLogic.lnk" "$INSTDIR\CedarLogic.exe"
FunctionEnd

; Uninstalling the previous version deletes the shortcut, and a silent update shows no checkbox.
Var HadDesktopShortcut

!macro RememberDesktopShortcut
  IfFileExists "$DESKTOP\CedarLogic.lnk" 0 +2
  StrCpy $HadDesktopShortcut 1
!macroend

!macro RestoreDesktopShortcut
  StrCmp $HadDesktopShortcut 1 0 +2
  Call CreateDesktopShortcut
!macroend

!define RememberDesktopShortcut "!insertmacro RememberDesktopShortcut"
!define RestoreDesktopShortcut "!insertmacro RestoreDesktopShortcut"

!endif
