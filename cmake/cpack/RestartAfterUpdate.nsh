/*
_____________________________________________________________________________

                     Close the old CedarLogic, start the new one
_____________________________________________________________________________

 A silent update waits for the running CedarLogic (closed by WinSparkleUpdater)
 to exit before touching anything, and starts the new one when it is done.

 Usage (include at the top level, since it defines a function):
   !include "RestartAfterUpdate.nsh"
   ${WaitForCedarLogicToExit}   ; called by RemovePreviousVersions, before anything is touched
   ${RestartCedarLogic}         ; after the files are written

 A hand-run install that finds CedarLogic open asks the user to close it.
_____________________________________________________________________________
*/

!ifndef RESTART_AFTER_UPDATE_NSH
!define RESTART_AFTER_UPDATE_NSH

; Three minutes of half-second polls, then a silent update gives up with nothing changed.
!define CEDARLOGIC_WAIT_POLLS 360
; The crash helper exits shortly after the program; ten seconds of polls covers it.
!define CEDARLOGIC_HELPER_POLLS 20

; Through Explorer, so the program runs as the user instead of inheriting the installer's elevation.
Function LaunchCedarLogic
  Exec '"$WINDIR\explorer.exe" "$INSTDIR\CedarLogic.exe"'
FunctionEnd

; Sets $R0 to 0 while a CedarLogic.exe passing the extra tasklist FILTER is running.
!macro _CedarLogicRunning FILTER
  nsExec::Exec '"$SYSDIR\cmd.exe" /C tasklist /FI "IMAGENAME eq CedarLogic.exe" ${FILTER} /NH | findstr /I /C:"CedarLogic.exe" >NUL'
  Pop $R0
!macroend

!macro WaitForCedarLogicToExit
  Push $R0
  Push $R1
  Push $R2
  Push $R3
  Push $R4

  StrCpy $R4 0  ; 1 once this session's copy has closed for the update, so it is reopened on abort

  ; Only a silent update closed this session's copy; a hand-run install asks the user instead.
  IfSilent 0 cedarlogic_wait_check
  System::Call 'kernel32::GetCurrentProcessId() i .R0'
  System::Call 'kernel32::ProcessIdToSessionId(i R0, *i .R2)'
  StrCpy $R1 0
  DetailPrint "Waiting for CedarLogic to close..."

  cedarlogic_wait_loop:
    !insertmacro _CedarLogicRunning '/FI "SESSION eq $R2"'
    StrCmp $R0 0 0 cedarlogic_wait_closed
    IntOp $R1 $R1 + 1
    IntCmp $R1 ${CEDARLOGIC_WAIT_POLLS} cedarlogic_wait_check
    Sleep 500
    Goto cedarlogic_wait_loop

  cedarlogic_wait_closed:
    IntCmp $R1 0 cedarlogic_wait_check
    StrCpy $R4 1

  cedarlogic_wait_check:
    ; A copy in any session holds files the uninstall would otherwise half-remove.
    !insertmacro _CedarLogicRunning ''
    StrCmp $R0 0 cedarlogic_wait_blocked
    StrCpy $R3 0

  cedarlogic_helper_loop:
    ; A loaded exe can't be opened for writing; tasklist can't tell whose crashpad_handler it is.
    IfFileExists "$INSTDIR\crashpad_handler.exe" 0 cedarlogic_wait_done
    ClearErrors
    FileOpen $R0 "$INSTDIR\crashpad_handler.exe" a
    IfErrors 0 cedarlogic_helper_free
    IntOp $R3 $R3 + 1
    IntCmp $R3 ${CEDARLOGIC_HELPER_POLLS} cedarlogic_wait_blocked
    Sleep 500
    Goto cedarlogic_helper_loop

  cedarlogic_helper_free:
    FileClose $R0
    Goto cedarlogic_wait_done

  cedarlogic_wait_blocked:
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "CedarLogic has not finished closing. Close every copy of it, then click Retry." /SD IDCANCEL IDRETRY cedarlogic_wait_check
    StrCmp $R4 1 0 cedarlogic_wait_abort
    Call LaunchCedarLogic
  cedarlogic_wait_abort:
    Abort "CedarLogic did not finish closing, so nothing was changed."

  cedarlogic_wait_done:
  Pop $R4
  Pop $R3
  Pop $R2
  Pop $R1
  Pop $R0
!macroend

!macro RestartCedarLogic
  ; Only for an update the user did not ask to watch. A hand-run installer ends
  ; on its own page, where starting the program unasked would be a surprise.
  IfSilent 0 cedarlogic_restart_done
  IfFileExists "$INSTDIR\CedarLogic.exe" 0 cedarlogic_restart_done
  Call LaunchCedarLogic
  cedarlogic_restart_done:
!macroend

!define WaitForCedarLogicToExit "!insertmacro WaitForCedarLogicToExit"
!define RestartCedarLogic "!insertmacro RestartCedarLogic"

!endif
