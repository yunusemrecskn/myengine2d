; MyEngine 2D — Windows kurulum programı (Inno Setup 6.3+)
;
; tools\windows\MyEngine.ps1 -Mode package çağırır; elle derlemek için:
;   ISCC.exe /DAppVersion=4.0.0 /DSourceDir=dist\MyEngine2D /DOutputDir=dist tools\windows\MyEngine2D.iss
;
; Varsayılan kurulum yönetici izni istemez (kullanıcının kendi Programlar
; klasörüne); kurulum sırasında "bütün kullanıcılar için" seçilebilir.
; Aynı AppId ile kurulan yeni sürüm eskisinin üstüne yazar: güncelleme, yeni
; Setup'ı çalıştırmaktır. Projeler (Belgeler\MyEngine Projeleri) ve ayarlar
; (%APPDATA%\MyEngine) kurulum klasöründe değildir; kaldırma onlara dokunmaz.

#ifndef AppVersion
  #error AppVersion tanımlı değil (/DAppVersion=x.y.z)
#endif
; Göreli yollar Inno'da SourceDir'e göre çözülür; hepsi depo köküne göre mutlak.
#define RepoDir AddBackslash(SourcePath) + "..\.."
#ifndef SourceDir
  #define SourceDir RepoDir + "\dist\MyEngine2D"
#endif
#ifndef OutputDir
  #define OutputDir RepoDir + "\dist"
#endif

#define AppName "MyEngine 2D"
#define AppExe  "MyEngine.exe"

[Setup]
; Sabit kimlik: güncellemelerde aynı kurulum bulunur. DEĞİŞTİRMEYİN.
AppId={{6C3F2A9E-4B71-4E58-9D2A-7F1C0B5E8A41}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=MyEngine
AppPublisherURL=https://github.com/MemoryHearth/MyEngine2D
AppSupportURL=https://github.com/MemoryHearth/MyEngine2D/issues
AppUpdatesURL=https://github.com/MemoryHearth/MyEngine2D/releases
VersionInfoVersion={#AppVersion}
VersionInfoProductName={#AppName}
VersionInfoDescription={#AppName} kurulumu
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog commandline
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Windows 10 1903+: uygulamaların UTF-8 kod sayfası (Türkçe karakterli yollar).
MinVersion=10.0.18362
SourceDir={#SourceDir}
OutputDir={#OutputDir}
OutputBaseFilename=MyEngine2D-{#AppVersion}-Windows-x64-Setup
SetupIconFile={#RepoDir}\cmake\AppIcon.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
; Çalışan editör güncellemeden önce kapatılır (Yeniden Başlatma Yöneticisi).
CloseApplications=yes
RestartApplications=no
ShowLanguageDialog=auto
#ifdef SignTool
SignTool={#SignTool}
SignedUninstaller=yes
#endif

[Languages]
Name: "tr"; MessagesFile: "compiler:Languages\Turkish.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
tr.LaunchApp=MyEngine 2D'yi şimdi aç
en.LaunchApp=Launch MyEngine 2D now

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[InstallDelete]
; Güncellemede eski sürümün motor verileri (şablonlar, script SDK'sı, oyun
; çalıştırıcısı) temizlenir; yeni sürümünkiler kopyalanır.
Type: filesandordirs; Name: "{app}\engine"

[Files]
Source: "*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"; WorkingDir: "{app}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchApp}"; Flags: nowait postinstall skipifsilent
