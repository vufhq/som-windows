; Minimal fixture for the 0.2 per-user installer contract: 32-bit uninstall registration,
; a custom destination, the original silent uninstaller, and leftover packaged assets.
Unicode true
Name "som upgrade test fixture"
OutFile "${OUTDIR}\legacy.exe"
InstallDir "${TESTROOT}\legacy install"
RequestExecutionLevel user
Section
  SetOutPath "$INSTDIR"
  File "${SRCDIR}\som.exe"
  FileOpen $0 "$INSTDIR\legacy-only.txt" w
  FileWrite $0 "Unrelated user file: preserve this."
  FileClose $0
  SetOutPath "$INSTDIR\web"
  FileOpen $0 "$INSTDIR\web\obsolete.js" w
  FileWrite $0 "Old packaged asset"
  FileClose $0
  SetOutPath "$INSTDIR\fonts"
  FileOpen $0 "$INSTDIR\fonts\obsolete.ttf" w
  FileWrite $0 "Old packaged font"
  FileClose $0
  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  WriteRegStr HKCU "Software\som-installer-test" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\som-installer-test" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\som-installer-test" "DisplayVersion" "0.2.0"
SectionEnd
Section "Uninstall"
  Delete "$INSTDIR\som.exe"
  Delete "$INSTDIR\uninstall.exe"
  RMDir /r "$INSTDIR\web"
  RMDir /r "$INSTDIR\fonts"
  RMDir "$INSTDIR"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\som-installer-test"
  DeleteRegKey HKCU "Software\som-installer-test"
SectionEnd
