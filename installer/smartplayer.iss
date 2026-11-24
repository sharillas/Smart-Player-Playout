; Instalador do Smart Player (Inno Setup 6).
;   iscc /DAppVersion=0.1.0 /DSourceDir=..\dist\SmartPlayer installer\smartplayer.iss
;
; Instala por utilizador (%LOCALAPPDATA%\Programs\SmartPlayer): as atualizações
; automáticas correm sem pedir permissões de administrador.
; Os projetos e o estado do show (%LOCALAPPDATA%\SmartPlayer) nunca são apagados.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\dist\SmartPlayer"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist"
#endif

[Setup]
AppId={{FEFD01BB-7DE8-473B-BE07-DE2D8BCC2976}
AppName=Smart Player
AppVersion={#AppVersion}
AppVerName=Smart Player {#AppVersion}
AppPublisher=SmartChoice
AppCopyright=Copyright (c) 2026 Smartchoice. MIT License.
VersionInfoVersion={#AppVersion}
VersionInfoCompany=SmartChoice
VersionInfoDescription=Smart Player Setup
; Atualizações instalam na pasta onde já está (o AppId não muda).
DefaultDirName={localappdata}\Programs\Smart Player
DefaultGroupName=Smart Player
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir={#OutputDir}
OutputBaseFilename=Smart-Player-Setup-{#AppVersion}
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
SetupIconFile=..\assets\logo\smartplayer.ico
UninstallDisplayName=Smart Player
UninstallDisplayIcon={app}\smartplayer-studio.exe
CloseApplications=yes
RestartApplications=no
; Primeiro passo: escolher Português ou English (também a língua do programa).
ShowLanguageDialog=yes
LanguageDetectionMethod=uilanguage

[Languages]
Name: "pt"; MessagesFile: "compiler:Languages\Portuguese.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
pt.DesktopIcon=Criar atalho no ambiente de trabalho
en.DesktopIcon=Create a desktop shortcut
pt.LaunchStudio=Abrir o Smart Player
en.LaunchStudio=Launch Smart Player
pt.StoppingEngine=A parar o motor do Smart Player...
en.StoppingEngine=Stopping the Smart Player engine...

[Tasks]
Name: "desktopicon"; Description: "{cm:DesktopIcon}"; Flags: unchecked

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[InstallDelete]
; Atalhos com o nome antigo (Smart Player).
Type: filesandordirs; Name: "{userprograms}\SmartPlayer"
Type: files; Name: "{userdesktop}\Smart Player Studio.lnk"

[Registry]
; Língua do programa = a escolhida no instalador (só na instalação normal: as
; atualizações silenciosas não mexem na escolha feita nas Definições).
Root: HKCU; Subkey: "Software\SmartChoice\Smart Player Studio"; ValueType: string; ValueName: "language"; ValueData: "pt_PT"; Languages: pt; Check: not WizardSilent
Root: HKCU; Subkey: "Software\SmartChoice\Smart Player Studio"; ValueType: string; ValueName: "language"; ValueData: "en"; Languages: en; Check: not WizardSilent

[Icons]
Name: "{group}\Smart Player"; Filename: "{app}\smartplayer-studio.exe"
Name: "{group}\{cm:UninstallProgram,Smart Player}"; Filename: "{uninstallexe}"
Name: "{userdesktop}\Smart Player"; Filename: "{app}\smartplayer-studio.exe"; Tasks: desktopicon

[Run]
; Instalação normal: caixa "Abrir o Smart Player" no fim.
Filename: "{app}\smartplayer-studio.exe"; Description: "{cm:LaunchStudio}"; Flags: nowait postinstall skipifsilent
; Atualização automática (silenciosa, /RELAUNCH=1): reabre o Studio sozinho.
Filename: "{app}\smartplayer-studio.exe"; Flags: nowait; Check: ShouldRelaunch

[Code]
function ShouldRelaunch: Boolean;
begin
  Result := ExpandConstant('{param:RELAUNCH|0}') = '1';
end;

// O watchdog primeiro (senão relançava o motor), depois o motor e o Studio.
procedure StopSmartPlayerProcesses;
var
  Code: Integer;
begin
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM smartplayer-watchdog.exe', '', SW_HIDE, ewWaitUntilTerminated, Code);
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM smartplayer-engine.exe', '', SW_HIDE, ewWaitUntilTerminated, Code);
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM smartplayer-studio.exe', '', SW_HIDE, ewWaitUntilTerminated, Code);
  // Uma conversao de "Otimizar video" a meio: o .part apaga-se na proxima execucao.
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM smartplayer-optimizer.exe', '', SW_HIDE, ewWaitUntilTerminated, Code);
  Sleep(500);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  WizardForm.StatusLabel.Caption := CustomMessage('StoppingEngine');
  StopSmartPlayerProcesses;
  Result := '';
end;

function InitializeUninstall: Boolean;
begin
  StopSmartPlayerProcesses;
  Result := True;
end;
