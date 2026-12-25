; Caisse Shawarma +213 - Edition XP installer (NSIS, XP compatible)
Unicode True
!include "MUI2.nsh"
Name "Caisse Shawarma +213 Win7 V1.1.0"
OutFile "..\dist\Caisse-Shawarma-213-Win7-V1.1.0-Setup.exe"
InstallDir "$PROGRAMFILES\Shawarma213\CaisseWin7"
InstallDirRegKey HKLM "Software\Shawarma213\CaisseWin7" "InstallDir"
RequestExecutionLevel admin
SetCompressor /SOLID lzma
VIProductVersion "1.1.0.0"
VIAddVersionKey "ProductName" "Caisse Shawarma +213 Win7"
VIAddVersionKey "CompanyName" "SHAWARMA +213"
VIAddVersionKey "FileDescription" "Caisse Shawarma +213 - Edition Windows 7 SP1 32-bit"
VIAddVersionKey "FileVersion" "1.1.0.0"
VIAddVersionKey "ProductVersion" "1.1.0"
VIAddVersionKey "InternalName" "CaisseShawarmaWin7"
VIAddVersionKey "OriginalFilename" "Caisse-Shawarma-213-Win7-V1.1.0-Setup.exe"
VIAddVersionKey "LegalCopyright" "Copyright (c) 2026 SHAWARMA +213"
!define MUI_ICON "caisse.ico"
!define MUI_UNICON "caisse.ico"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\Caisse-Shawarma-213-Win7.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Lancer la caisse"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "French"
Section "Caisse Shawarma +213 Win7" SecMain
  SetShellVarContext all
  SetOutPath "$INSTDIR"
  File "..\dist\Caisse-Shawarma-213-Win7.exe"
  File "caisse.ico"
  SetOutPath "$INSTDIR\assets\images"
  File "..\assets\images\*.*"
  SetOutPath "$INSTDIR\assets\icons"
  File "..\assets\icons\*.*"
  SetOutPath "$INSTDIR\assets\fonts"
  File "..\assets\fonts\*.*"
  SetOutPath "$INSTDIR"
  WriteUninstaller "$INSTDIR\Desinstaller.exe"
  WriteRegStr HKLM "Software\Shawarma213\CaisseWin7" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CaisseShawarmaWin7" "DisplayName" "Caisse Shawarma +213 Win7"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CaisseShawarmaWin7" "UninstallString" "$INSTDIR\Desinstaller.exe"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CaisseShawarmaWin7" "DisplayVersion" "1.1.0"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CaisseShawarmaWin7" "Publisher" "SHAWARMA +213"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CaisseShawarmaWin7" "DisplayIcon" "$INSTDIR\caisse.ico,0"
  ; Raccourcis : icone explicite sur caisse.ico (BMP/DIB, XP) installee a cote
  ; de l'exe. On supprime d'abord les anciens raccourcis (mise a jour) pour
  ; forcer XP a relire l'icone au lieu du cache / icone generique.
  Delete "$DESKTOP\Caisse Shawarma +213 Win7.lnk"
  CreateShortcut "$DESKTOP\Caisse Shawarma +213 Win7.lnk" "$INSTDIR\Caisse-Shawarma-213-Win7.exe" "" "$INSTDIR\caisse.ico" 0
  CreateDirectory "$SMPROGRAMS\Caisse Shawarma +213 Win7"
  Delete "$SMPROGRAMS\Caisse Shawarma +213 Win7\Caisse Shawarma +213 Win7.lnk"
  CreateShortcut "$SMPROGRAMS\Caisse Shawarma +213 Win7\Caisse Shawarma +213 Win7.lnk" "$INSTDIR\Caisse-Shawarma-213-Win7.exe" "" "$INSTDIR\caisse.ico" 0
  Delete "$SMPROGRAMS\Caisse Shawarma +213 Win7\Desinstaller.lnk"
  CreateShortcut "$SMPROGRAMS\Caisse Shawarma +213 Win7\Desinstaller.lnk" "$INSTDIR\Desinstaller.exe" "" "$INSTDIR\caisse.ico" 0
  ; Demarrage automatique avec Windows (defaut : oui).
  ; Si l'utilisateur l'a desactive dans Reglages, le marqueur autostart-off
  ; (donnees All Users) preserve son choix lors d'une mise a jour.
  Delete "$SMSTARTUP\Caisse Shawarma +213 Win7.lnk"
  IfFileExists "$APPDATA\Shawarma213\CaisseWin7\autostart-off" autostart_off
    CreateShortcut "$SMSTARTUP\Caisse Shawarma +213 Win7.lnk" "$INSTDIR\Caisse-Shawarma-213-Win7.exe" "" "$INSTDIR\caisse.ico" 0
  autostart_off:
  ; Donnees SQLite : ProgramData\Shawarma213\CaisseWin7 writable by every
  ; Windows user (caisse runs non-admin). SID Users = S-1-5-32-545 (locale-proof).
  CreateDirectory "$APPDATA\Shawarma213\CaisseWin7"
  CreateDirectory "$APPDATA\Shawarma213\CaisseWin7\photos"
  CreateDirectory "$APPDATA\Shawarma213\CaisseWin7\sauvegardes"
  ExecWait 'icacls "$APPDATA\Shawarma213\CaisseWin7" /grant *S-1-5-32-545:(OI)(CI)M /T /Q'
  ; Rafraichir le cache d'icones de l'Explorateur (SHCNE_ASSOCCHANGED)
  System::Call 'shell32::SHChangeNotify(i 0x8000000, i 0, i 0, i 0)' 
SectionEnd
Section "Uninstall"
  SetShellVarContext all
  Delete "$SMSTARTUP\Caisse Shawarma +213 Win7.lnk"
  Delete "$APPDATA\Shawarma213\CaisseWin7\autostart-off"
  Delete "$DESKTOP\Caisse Shawarma +213 Win7.lnk"
  RMDir /r "$SMPROGRAMS\Caisse Shawarma +213 Win7"
  RMDir /r "$INSTDIR\assets"
  Delete "$INSTDIR\Caisse-Shawarma-213-Win7.exe"
  Delete "$INSTDIR\caisse.ico"
  Delete "$INSTDIR\Desinstaller.exe"
  RMDir "$INSTDIR"
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\CaisseShawarmaWin7"
  DeleteRegKey HKLM "Software\Shawarma213\CaisseWin7"
  ; Donnees conservees : All Users\Application Data\Shawarma213\CaisseWin7 (jamais touche)
SectionEnd
