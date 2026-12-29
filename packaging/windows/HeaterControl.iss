; Inno Setup script. build-packages.ps1 passes AppVersion, SourceDir and OutputDir.
[Setup]
AppId={{7C1E4C0B-5B0E-4B57-9E0B-3D0C6B1A9F42}
AppName=Heater Control
AppVersion={#AppVersion}
AppPublisher=KC9oXP
AppPublisherURL=https://github.com/KC9oXP/Chinesium-Diesel-Air-Heater
VersionInfoVersion={#AppVersion}
DefaultDirName={autopf}\Heater Control
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041
LicenseFile={#SourceDir}\LICENSE.txt
SetupIconFile=..\..\src\app.ico
UninstallDisplayIcon={app}\HeaterControl.exe
OutputDir={#OutputDir}
OutputBaseFilename=HeaterControl-{#AppVersion}-windows-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Tasks]
Name: desktopicon; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\Heater Control"; Filename: "{app}\HeaterControl.exe"
Name: "{autodesktop}\Heater Control"; Filename: "{app}\HeaterControl.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\HeaterControl.exe"; Description: "{cm:LaunchProgram,Heater Control}"; Flags: nowait postinstall skipifsilent
