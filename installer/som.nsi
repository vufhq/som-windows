; som for Windows installer. Per-user install: no admin prompt.
; Built by build.ps1:  makensis /DVERSION=x.y.z /DSRCDIR=<build\Release> /DOUTDIR=<dist> som.nsi

Unicode true
!include "MUI2.nsh"

!ifndef VERSION
  !define VERSION "0.1.0"
!endif
!ifndef SRCDIR
  !error "Pass /DSRCDIR=<folder containing som.exe>"
!endif
!ifndef OUTDIR
  !define OUTDIR "..\dist"
!endif

!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\som"
!define WEBVIEW2_GUID "{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}"

Name "som"
OutFile "${OUTDIR}\som-setup-${VERSION}.exe"
InstallDir "$LOCALAPPDATA\Programs\som"
InstallDirRegKey HKCU "Software\som" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID lzma
BrandingText "som ${VERSION}"

VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "som"
VIAddVersionKey "FileDescription" "som installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "som"

!define MUI_ICON "..\resources\som.ico"
!define MUI_UNICON "..\resources\som.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\som.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Open som"

!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
  ; Playback runs in the Microsoft Edge WebView2 Runtime, which ships with Windows 11.
  ReadRegStr $0 HKLM "SOFTWARE\WOW6432Node\Microsoft\EdgeUpdate\Clients\${WEBVIEW2_GUID}" "pv"
  StrCmp $0 "" 0 found
  ReadRegStr $0 HKCU "Software\Microsoft\EdgeUpdate\Clients\${WEBVIEW2_GUID}" "pv"
  StrCmp $0 "" 0 found
  MessageBox MB_YESNO|MB_ICONINFORMATION "som plays music through the Microsoft Edge WebView2 Runtime, which isn't installed.$\r$\n$\r$\nOpen Microsoft's download page now?" IDNO found
  ExecShell "open" "https://go.microsoft.com/fwlink/p/?LinkId=2124703"
  found:
FunctionEnd

Section "som"
  ; Close a running copy so its files can be replaced.
  nsExec::Exec 'taskkill /IM som.exe /F'
  Sleep 300

  SetOutPath "$INSTDIR"
  File "${SRCDIR}\som.exe"
  SetOutPath "$INSTDIR\web"
  File /r "${SRCDIR}\web\*.*"
  SetOutPath "$INSTDIR\fonts"
  File /r "${SRCDIR}\fonts\*.*"
  SetOutPath "$INSTDIR"

  WriteUninstaller "$INSTDIR\uninstall.exe"
  CreateShortcut "$SMPROGRAMS\som.lnk" "$INSTDIR\som.exe" "" "$INSTDIR\som.exe" 0

  WriteRegStr HKCU "Software\som" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "som"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "Publisher" "som"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\som.exe"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
SectionEnd

Section "Uninstall"
  nsExec::Exec 'taskkill /IM som.exe /F'
  Sleep 300
  Delete "$SMPROGRAMS\som.lnk"
  Delete "$INSTDIR\som.exe"
  Delete "$INSTDIR\uninstall.exe"
  RMDir /r "$INSTDIR\web"
  RMDir /r "$INSTDIR\fonts"
  RMDir "$INSTDIR"
  ; Player cache. Preferences in %APPDATA%\som are kept for a reinstall.
  RMDir /r "$LOCALAPPDATA\som\WebView2"
  RMDir "$LOCALAPPDATA\som"
  DeleteRegKey HKCU "${UNINSTALL_KEY}"
  DeleteRegKey HKCU "Software\som"
SectionEnd
