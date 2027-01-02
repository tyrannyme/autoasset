Unicode true
RequestExecutionLevel user
SilentInstall silent
SilentUnInstall silent
SetCompressor /SOLID lzma
!include "FileFunc.nsh"
!include "LogicLib.nsh"
!include "recipe.nsh"
!ifndef LAB
  !include "WinMessages.nsh"
!endif
Name "${NAME}"
Icon "icon.ico"
UninstallIcon "icon.ico"
OutFile "payload.exe"
InstallDir "$LOCALAPPDATA\Programs\${COMMAND}-native"
!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${GUID}"
!define APP "Software\${GUID}"
Var args
Var old
Var prior
Var staged
Var result
Var broken
!ifdef ALIAS
  Var second
!endif
!ifdef UPDATER
  Var migrated
!endif

Section
  SetRegView 64
  SetShellVarContext current
  ${GetParameters} $args
  !ifdef LAB
    ReadEnvStr $INSTDIR "AUTO_TEST_ROOT"
    StrCmp $INSTDIR "" fail
    StrCpy $INSTDIR "$INSTDIR\native"
  !endif
  ${GetOptions} "$args" "--waitpid=" $0
  ${If} $0 != ""
    System::Call 'kernel32::OpenProcess(i 0x100000, i 0, i r0) p.r1'
    ${If} $1 P<> 0
      System::Call 'kernel32::WaitForSingleObject(p r1, i 60000) i.r2'
      System::Call 'kernel32::CloseHandle(p r1)'
      StrCmp $2 0 +2
      Goto fail
    ${EndIf}
  ${EndIf}
  InitPluginsDir
  File /oname=$PLUGINSDIR\path.exe "path.exe"
  ReadRegStr $old HKCU "${APP}" InstallLocation
  ReadRegStr $prior HKCU "${KEY}" DisplayVersion
  !ifdef ALIAS
    ; The command's old name is only for people who have it: from here, or from the program this was once called.
    StrCpy $second 0
    ${If} ${FileExists} "$INSTDIR\${ALIAS}.exe"
    ${OrIf} ${FileExists} "$INSTDIR\${ALIAS}.com"
      StrCpy $second 1
    ${ElseIf} $old != ""
    ${AndIf} $old != $INSTDIR
      StrCpy $second 1
    ${EndIf}
  !endif
  IfFileExists "$INSTDIR\current" 0 stage
  ; Recover if a previous installer committed the pointer but stopped
  ; before finishing registration. Never overwrite the active version.
  FileOpen $0 "$INSTDIR\current" r
  FileRead $0 $1
  FileClose $0
  StrCmp $1 "${VER}" mend
  StrCmp $old $INSTDIR 0 fail
stage:
  ; On rollback remove only a new folder created by this installation.
  IfFileExists "$INSTDIR\v${VER}\*.*" +2 0
  StrCpy $staged 1
  ClearErrors
  SetOutPath "$INSTDIR\v${VER}"
  File /r "windows\*.*"
  IfErrors fail
  SetOutPath "$INSTDIR"
  IfFileExists "$INSTDIR\current" launcher_ready 0
  File /oname=${COMMAND}.exe "launch.exe"
  !ifdef ALIAS
    ${If} $second == 1
      File /oname=${ALIAS}.exe "launch.exe"
    ${EndIf}
  !endif
launcher_ready:
  IfFileExists "$INSTDIR\${COMMAND}.com" +2
  File /oname=${COMMAND}.com "launch.com"
  !ifdef ALIAS
    ${If} $second == 1
    ${AndIfNot} ${FileExists} "$INSTDIR\${ALIAS}.com"
      File /oname=${ALIAS}.com "launch.com"
    ${EndIf}
  !endif
  File "icon.ico"
  WriteUninstaller "$INSTDIR\Uninstall ${NAME}.exe"
  IfErrors fail
  ExecWait '"$PLUGINSDIR\path.exe" sync "$INSTDIR\v${VER}"' $0
  IfErrors fail
  StrCmp $0 0 +2
  Goto fail
  !ifdef LAB
    ReadEnvStr $1 "AUTO_TEST_CUT"
    StrCmp $1 "before" fail
  !endif
  ClearErrors
  FileOpen $0 "$INSTDIR\pending" w
  IfErrors fail
  !ifdef LAB
    StrCmp $1 "open" cut_pending
  !endif
  FileWrite $0 "${VER}"
  IfErrors cut_pending
  !ifdef LAB
    StrCmp $1 "write" cut_pending
  !endif
  System::Call 'kernel32::FlushFileBuffers(p r0) i.r1'
  FileClose $0
  IfErrors fail
  StrCmp $1 1 +2
  Goto fail
  !ifdef LAB
    ReadEnvStr $1 "AUTO_TEST_CUT"
    StrCmp $1 "flush" fail
  !endif
  System::Call 'kernel32::MoveFileExW(w "$INSTDIR\pending", w "$INSTDIR\current", i 9) i.r1'
  StrCmp $1 1 +2
  Goto fail
  StrCpy $staged 0
  !ifdef LAB
    ReadEnvStr $1 "AUTO_TEST_CUT"
    StrCmp $1 "after" fail
  !endif
  Goto resume
mend:
  ; Somebody who runs the setup of the version they have may want it repaired.
  ClearErrors
  SetOutPath "$PLUGINSDIR\mend\v${VER}"
  File /r "windows\*.*"
  SetOutPath "$PLUGINSDIR\mend"
  File /oname=${COMMAND}.com "launch.com"
  !ifdef ALIAS
    ${If} $second == 1
      File /oname=${ALIAS}.com "launch.com"
    ${EndIf}
  !endif
  File "icon.ico"
  WriteUninstaller "$PLUGINSDIR\mend\Uninstall ${NAME}.exe"
  SetOutPath "$INSTDIR"
  StrCpy $broken 1
  IfErrors resume
  ExecWait '"$PLUGINSDIR\path.exe" mend "$PLUGINSDIR\mend" "$INSTDIR"' $broken
resume:
  ; A first upgrade comes from electron-builder's separate per-user folder.
  ; Only run the expected product's own uninstaller. Never delete that tree ourselves.
  StrCmp $old "" register
  StrCmp $old $INSTDIR register
  IfFileExists "$old\Uninstall ${LEGACY}.exe" 0 register
  InitPluginsDir
  ClearErrors
  CopyFiles /SILENT "$old\Uninstall ${LEGACY}.exe" "$PLUGINSDIR\previous.exe"
  IfErrors fail
  ; Electron may still be releasing its resources when it hands off.
  StrCpy $2 5
retry:
  ClearErrors
  ExecWait '"$PLUGINSDIR\previous.exe" /S /KEEP_APP_DATA /currentuser --updated _?=$old' $0
  IfErrors fail
  StrCmp $0 0 removed
  IntOp $2 $2 - 1
  StrCmp $2 0 fail
  Sleep 500
  Goto retry
removed:
  Delete "$old\Uninstall ${LEGACY}.exe"
  RMDir "$old"
  !ifdef BRIDGE
    ; Recreate only the three launch addresses handed to clients. Never
    ; remove an unknown directory tree or edit an agent's configuration.
    ClearErrors
    SetOutPath "$old"
    File /oname=${ALIAS}.exe "bridge.exe"
    SetOutPath "$old\resources\bin"
    File /oname=${ALIAS}.cmd "bridge.cmd"
    SetOutPath "$old\resources\cli"
    File /oname=${ALIAS}.mjs "bridge.mjs"
    IfErrors fail
    WriteRegStr HKCU "${APP}" BridgeDir "$old"
    SetOutPath "$INSTDIR"
  !endif
  !ifdef UPDATER
    ; Only a successful Electron handoff needs this one-time helper.
    ClearErrors
    File /oname=$INSTDIR\v${VER}\finish-migration.exe "finish-migration.exe"
    IfErrors fail
    StrCpy $migrated 1
  !endif
register:
  ClearErrors
  WriteRegStr HKCU "${APP}" InstallLocation "$INSTDIR"
  WriteRegStr HKCU "${KEY}" DisplayName "${NAME}"
  WriteRegStr HKCU "${KEY}" DisplayVersion "${VER}"
  WriteRegStr HKCU "${KEY}" DisplayIcon "$INSTDIR\icon.ico"
  WriteRegStr HKCU "${KEY}" InstallLocation "$INSTDIR"
  WriteRegStr HKCU "${KEY}" UninstallString '"$INSTDIR\Uninstall ${NAME}.exe"'
  WriteRegStr HKCU "${KEY}" QuietUninstallString '"$INSTDIR\Uninstall ${NAME}.exe" /S'
  WriteRegDWORD HKCU "${KEY}" NoModify 1
  WriteRegDWORD HKCU "${KEY}" NoRepair 1
  !insertmacro Associations
  IfErrors fail
  !ifndef LAB
    CreateShortcut "$SMPROGRAMS\${NAME}.lnk" "$INSTDIR\${COMMAND}.exe" "" "$INSTDIR\icon.ico"
  !endif
  ClearErrors
  ExecWait '"$PLUGINSDIR\path.exe" add "${ENV}" "$INSTDIR"' $0
  IfErrors fail
  StrCmp $0 0 +2
  Goto fail
  !ifndef LAB
    SendMessage ${HWND_BROADCAST} ${WM_SETTINGCHANGE} 0 "STR:Environment" /TIMEOUT=2000
  !endif
  StrCmp $old $INSTDIR 0 installed
  StrCmp $prior "" installed
  StrCmp $prior "${VER}" installed
  StrLen $0 "$prior"
  System::Call 'shlwapi::StrSpnW(w "$prior", w "0123456789.") i.r1'
  StrCmp $0 $1 +2
  Goto installed
  IfFileExists "$INSTDIR\v$prior\channel.json" 0 installed
  RMDir /r "$INSTDIR\v$prior"
installed:
  ; The new version is in place. Nothing from here on can undo it.
  File /oname=$PLUGINSDIR\launch.exe "launch.exe"
  ExecWait '"$PLUGINSDIR\path.exe" launcher "$PLUGINSDIR\launch.exe" "$INSTDIR\${COMMAND}.exe"'
  !ifdef ALIAS
    ${If} $second == 1
      ExecWait '"$PLUGINSDIR\path.exe" launcher "$PLUGINSDIR\launch.exe" "$INSTDIR\${ALIAS}.exe"'
    ${EndIf}
  !endif
  StrCpy $result 0
  StrCmp $broken "" finish
  StrCmp $broken 0 finish
  StrCpy $result 1
  Goto finish
cut_pending:
  FileClose $0
fail:
  StrCpy $result 1
  StrCmp $staged 1 0 reopen
  SetOutPath "$INSTDIR"
  Delete "$INSTDIR\pending"
  RMDir /r "$INSTDIR\v${VER}"
reopen:
  ; A forced restart after a failed native update still has a working
  ; launcher. The current pointer decides which version actually boots.
  StrCmp $old $INSTDIR 0 done_install
  IfFileExists "$INSTDIR\current" 0 done_install
  IfFileExists "$INSTDIR\${COMMAND}.exe" 0 done_install
  System::Call 'kernel32::SetEnvironmentVariableW(w "AUTO_UPDATE_FAILED", w "1")'
finish:
  ; A running Windows installer cannot remove its own image. Expire only
  ; the last attempted download, never another pending transfer.
  ClearErrors
  ReadRegDWORD $1 HKCU "${APP}" AppliedPid
  IfErrors remember
  Delete "$INSTDIR\update-$1.exe"
  DeleteRegValue HKCU "${APP}" AppliedPid
remember:
  ClearErrors
  ${GetOptions} "$args" "--waitpid=" $0
  IfErrors launch
  WriteRegDWORD HKCU "${APP}" AppliedPid $0
launch:
  ClearErrors
  ${GetOptions} "$args" "--force-run" $0
  IfErrors 0 open
  ; Updaters and scripts pass one of these. Without both, a person started
  ; the setup and has seen nothing so far.
  ClearErrors
  ${GetOptions} "$args" "/S" $0
  IfErrors 0 done_install
  ClearErrors
  ${GetOptions} "$args" "--updated" $0
  IfErrors 0 done_install
open:
  Exec '"$INSTDIR\${COMMAND}.exe"'
done_install:
  !ifdef UPDATER
    ; The downloaded setup may itself be in pending. Do not wait here.
    ${If} $migrated == 1
    ${AndIf} $result == 0
      System::Call 'kernel32::GetCurrentProcessId() i.r0'
      Exec '"$INSTDIR\v${VER}\finish-migration.exe" $0'
    ${EndIf}
  !endif
  SetErrorLevel $result
  Quit
SectionEnd

Section "Uninstall"
  SetRegView 64
  SetShellVarContext current
  ReadRegStr $old HKCU "${APP}" InstallLocation
  StrCmp $old $INSTDIR 0 done
  InitPluginsDir
  File /oname=$PLUGINSDIR\path.exe "path.exe"
  ExecWait '"$PLUGINSDIR\path.exe" remove "${ENV}" "$INSTDIR"' $0
  !ifndef LAB
    SendMessage ${HWND_BROADCAST} ${WM_SETTINGCHANGE} 0 "STR:Environment" /TIMEOUT=2000
  !endif
  !insertmacro RemoveAssociations
  !ifndef LAB
    Delete "$SMPROGRAMS\${NAME}.lnk"
  !endif
  !ifdef BRIDGE
    ReadRegStr $0 HKCU "${APP}" BridgeDir
    StrCmp $0 "" no_bridge
    Delete "$0\${ALIAS}.exe"
    Delete "$0\resources\bin\${ALIAS}.cmd"
    Delete "$0\resources\cli\${ALIAS}.mjs"
    RMDir "$0\resources\cli"
    RMDir "$0\resources\bin"
    RMDir "$0\resources"
    RMDir "$0"
no_bridge:
  !endif
  DeleteRegKey HKCU "${KEY}"
  DeleteRegKey HKCU "${APP}"
  !ifdef LAB
    DeleteRegKey HKCU "Software\${ID}"
  !endif
  RMDir /r "$INSTDIR"
done:
SectionEnd
