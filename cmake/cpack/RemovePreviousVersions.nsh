/*
_____________________________________________________________________________

                     Remove previous installations
_____________________________________________________________________________

 Uninstalls every CedarLogic registered in Add/Remove Programs before the new
 files go in: the current "CedarLogic" key, and the "CedarLogic <version>" keys
 that releases up to and including 3.2.0 left behind, one per release, each in
 its own folder.

 Usage (DesktopShortcut.nsh must already be included at the top level):
   !include "RemovePreviousVersions.nsh"
   ${RemovePreviousVersions}

 The installer is 32-bit, so these HKLM reads go to SOFTWARE\WOW6432Node,
 which is where the old 32-bit installers wrote them.
_____________________________________________________________________________
*/

!ifndef REMOVE_PREVIOUS_VERSIONS_NSH
!define REMOVE_PREVIOUS_VERSIONS_NSH

!include "${__FILEDIR__}\RestartAfterUpdate.nsh"

; Must match CPACK_PACKAGE_VENDOR in CMakeLists.txt; CPack records each install's folder under it.
!define PREVIOUS_VENDOR "Cedarville University"
!define PREVIOUS_UNINST_ROOT "Software\Microsoft\Windows\CurrentVersion\Uninstall"

!macro RemovePreviousVersions
  Push $R0  ; enumeration index
  Push $R1  ; subkey name, e.g. "CedarLogic" or "CedarLogic 3.1.2"
  Push $R2  ; name prefix under test
  Push $R3  ; UninstallString
  Push $R4  ; install directory

  ; A running copy would keep its files while its uninstaller removed the key and shortcuts.
  ${WaitForCedarLogicToExit}
  ${RememberDesktopShortcut}

  StrCpy $R0 0

  previous_next:
    EnumRegKey $R1 HKLM "${PREVIOUS_UNINST_ROOT}" $R0
    StrCmp $R1 "" previous_done

    StrCmp $R1 "CedarLogic" previous_found
    ; The trailing space matches only the old version-stamped names.
    StrCpy $R2 $R1 11
    StrCmp $R2 "CedarLogic " 0 previous_skip

  previous_found:
    ReadRegStr $R3 HKLM "${PREVIOUS_UNINST_ROOT}\$R1" "UninstallString"
    StrCmp $R3 "" previous_skip

    ReadRegStr $R4 HKLM "Software\${PREVIOUS_VENDOR}\$R1" ""
    StrCmp $R4 "" previous_skip

    DetailPrint "Removing previous installation: $R1"
    ; _?= runs the uninstaller in place, so ExecWait waits but it cannot delete itself.
    ExecWait '$R3 /S _?=$R4'
    ; The program surviving means the uninstall did not finish; keep its uninstaller.
    IfFileExists "$R4\CedarLogic.exe" previous_recheck
    ; The current folder is about to be written into, so it stays.
    StrCmp $R4 $INSTDIR previous_recheck
    Delete "$R4\Uninstall.exe"
    ; Plain RMDir: leave a stray folder rather than delete a tree we did not verify.
    RMDir "$R4"

  previous_recheck:
    ; A removed key shifts the later ones into this index; a surviving one is stepped over.
    ReadRegStr $R3 HKLM "${PREVIOUS_UNINST_ROOT}\$R1" "UninstallString"
    StrCmp $R3 "" previous_next

  previous_skip:
    IntOp $R0 $R0 + 1
    Goto previous_next

  previous_done:
  Pop $R4
  Pop $R3
  Pop $R2
  Pop $R1
  Pop $R0
!macroend

!define RemovePreviousVersions "!insertmacro RemovePreviousVersions"

!endif
