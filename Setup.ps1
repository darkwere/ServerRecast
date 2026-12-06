<#
.SYNOPSIS
Installs what the ServerRecast plugin needs and builds RecastDemo.

.DESCRIPTION
1. Gets recastnavigation: git submodule update --init --remote, or git clone
   when the plugin is not a git clone (for example a downloaded zip).
2. Downloads premake 5.0.0-beta8 and the SDL2 2.32.10 development package
   for Visual C++ from GitHub and checks their SHA-256.
3. Generates the RecastDemo solution with premake for the newest Visual Studio
   (2026 or 2022) and builds RecastDemo Release x64.
4. With -Project, also builds the plugin for that Unreal Engine 4.27 project.

Steps that are already done are skipped, so the script can be run again,
for example after git submodule update --remote.
Needs git and Visual Studio 2026 or 2022 with the Desktop development with C++ workload.
recastnavigation itself is not changed: the script only adds the downloaded tools
and the build output to its RecastDemo folder.

.PARAMETER VisualStudio
Auto (default) uses the newest installed Visual Studio; 2026 or 2022 picks one.

.PARAMETER Project
Path to a .uproject that has this plugin in its Plugins folder.
The plugin is then built for the project's editor with Unreal Engine 4.27.

.PARAMETER EngineDir
Unreal Engine 4.27 folder (the one that contains Engine). When it is omitted,
the engine is found from the project's EngineAssociation.

.PARAMETER RunTests
Runs the recastnavigation tests after RecastDemo is built.

.EXAMPLE
.\Setup.ps1

.EXAMPLE
.\Setup.ps1 -Project "D:\Projects\MyGame\MyGame.uproject" -RunTests
#>
[CmdletBinding()]
param(
    [ValidateSet('Auto', '2026', '2022')]
    [string]$VisualStudio = 'Auto',
    [string]$Project,
    [string]$EngineDir,
    [switch]$RunTests
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'   # Invoke-WebRequest is very slow with the progress bar in Windows PowerShell
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

$PluginDir = $PSScriptRoot
$RecastDir = Join-Path $PluginDir 'recastnavigation'
$DemoDir = Join-Path $RecastDir 'RecastDemo'
$RecastUrl = 'https://github.com/recastnavigation/recastnavigation.git'

# Pinned downloads: the SHA-256 values are the digests GitHub publishes for these release assets
$Premake = @{
    Version = '5.0.0-beta8'
    Url     = 'https://github.com/premake/premake-core/releases/download/v5.0.0-beta8/premake-5.0.0-beta8-windows.zip'
    Sha256  = 'E64CE2ED8778E0098F63674CCA61FE33941B5F0C8D9A4AFD651152BDEA3758AB'
}
$Sdl = @{
    Version = '2.32.10'
    Url     = 'https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-VC.zip'
    Sha256  = 'AF347939395A58B365846AAEA27391E69F9EC9D4DD650D6AC40802159B418A6E'
    Folder  = 'SDL2-2.32.10'
}

function Write-Step([string]$Message) {
    Write-Host ''
    Write-Host "==> $Message" -ForegroundColor Cyan
}

function Write-Done([string]$Message) {
    Write-Host "    $Message" -ForegroundColor Green
}

# Runs a program and stops the script when it fails. Windows PowerShell turns the stderr
# of programs into errors when the output is redirected, so stderr is not treated as a failure.
function Invoke-Tool([string]$FilePath, [string[]]$Arguments, [string]$WorkingDirectory = $PluginDir) {
    $Saved = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    Push-Location $WorkingDirectory
    try {
        & $FilePath @Arguments 2>&1 | ForEach-Object { Write-Host "    $_" }
        $ExitCode = $LASTEXITCODE
    }
    finally {
        Pop-Location
        $ErrorActionPreference = $Saved
    }
    if ($ExitCode -ne 0) {
        throw "$(Split-Path $FilePath -Leaf) $($Arguments -join ' ') failed with exit code $ExitCode."
    }
}

# .NET instead of Get-FileHash and Expand-Archive: Windows PowerShell started from PowerShell 7
# inherits PowerShell 7's module path and may not load those cmdlets
function Get-Sha256([string]$Path) {
    $Sha = [Security.Cryptography.SHA256]::Create()
    $Stream = [IO.File]::OpenRead($Path)
    try {
        return [BitConverter]::ToString($Sha.ComputeHash($Stream)).Replace('-', '')
    }
    finally {
        $Stream.Dispose()
        $Sha.Dispose()
    }
}

function Expand-Zip([string]$Zip, [string]$Destination) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($Zip, $Destination)
}

function New-TempFolder {
    $Path = Join-Path ([IO.Path]::GetTempPath()) ('ServerRecastSetup-' + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $Path | Out-Null
    return $Path
}

# Downloads a pinned zip into an empty temporary folder, checks its SHA-256 and extracts it there.
function Get-PinnedZip([hashtable]$Package) {
    $Temp = New-TempFolder
    $Zip = Join-Path $Temp (Split-Path $Package.Url -Leaf)
    Write-Host "    Downloading $($Package.Url)"
    Invoke-WebRequest -Uri $Package.Url -OutFile $Zip -UseBasicParsing
    $Hash = Get-Sha256 $Zip
    if ($Hash -ne $Package.Sha256) {
        Remove-Item -Recurse -Force $Temp
        throw "SHA-256 of $(Split-Path $Zip -Leaf) is $Hash, expected $($Package.Sha256). The download was not used."
    }
    Expand-Zip $Zip (Join-Path $Temp 'files')
    return $Temp
}

function Test-Git {
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
        throw 'git was not found. Install Git for Windows (https://git-scm.com) and run the script again.'
    }
}

function Install-RecastNavigation {
    Write-Step 'recastnavigation'
    if (Test-Path (Join-Path $DemoDir 'premake5.lua')) {
        Write-Done "Already present in $RecastDir"
        return
    }
    Test-Git
    if (Test-Path (Join-Path $PluginDir '.git')) {
        Invoke-Tool 'git' @('submodule', 'update', '--init', '--remote', 'recastnavigation')
    }
    else {
        # A zip of the plugin has an empty recastnavigation folder instead of the submodule
        if (Test-Path $RecastDir) {
            if (Get-ChildItem -Force $RecastDir) {
                throw "$RecastDir is not empty but has no RecastDemo\premake5.lua. Delete the folder and run the script again."
            }
            Remove-Item $RecastDir
        }
        Invoke-Tool 'git' @('clone', '--depth', '1', $RecastUrl, $RecastDir)
    }
    if (-not (Test-Path (Join-Path $DemoDir 'premake5.lua'))) {
        throw "recastnavigation was not found in $RecastDir after git finished."
    }
    Write-Done "Got recastnavigation into $RecastDir"
}

function Install-Premake {
    Write-Step "premake $($Premake.Version)"
    $Exe = Join-Path $DemoDir 'premake5.exe'
    if (Test-Path $Exe) {
        $Saved = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        try {
            $Version = (& $Exe --version 2>&1) -join ' '
        }
        finally {
            $ErrorActionPreference = $Saved
        }
        if ($Version -match [regex]::Escape($Premake.Version)) {
            Write-Done "Already present: $Exe"
            return
        }
        # Other premake versions break the RecastDemo post-build copy step (MSB3073)
        Write-Host "    Replacing $Exe ($Version)"
    }
    $Temp = Get-PinnedZip $Premake
    try {
        Copy-Item -Force (Join-Path $Temp 'files\premake5.exe') $Exe
    }
    finally {
        Remove-Item -Recurse -Force $Temp
    }
    Write-Done "Installed $Exe"
}

function Install-Sdl {
    Write-Step "SDL2 $($Sdl.Version) for Visual C++"
    $Target = Join-Path $DemoDir 'Contrib\SDL'
    if (Test-Path (Join-Path $Target 'lib\x64\SDL2.lib')) {
        Write-Done "Already present: $Target"
        return
    }
    if (Test-Path $Target) {
        throw "$Target exists but has no lib\x64\SDL2.lib (it is not the Visual C++ development package). Delete the folder and run the script again."
    }
    $Temp = Get-PinnedZip $Sdl
    try {
        Move-Item (Join-Path $Temp "files\$($Sdl.Folder)") $Target
    }
    finally {
        Remove-Item -Recurse -Force $Temp
    }
    Write-Done "Installed $Target"
}

function Find-VisualStudio {
    Write-Step 'Visual Studio'
    $VsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $Help = 'Install Visual Studio 2026 or 2022 with the Desktop development with C++ workload.'
    if (-not (Test-Path $VsWhere)) {
        throw "Visual Studio was not found. $Help"
    }
    $Json = & $VsWhere -products * -prerelease -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json -utf8
    # Not wrapped in @(): Windows PowerShell returns the whole JSON array as one object
    $Found = ($Json -join "`n") | ConvertFrom-Json
    $Known = @{ 18 = '2026'; 17 = '2022' }
    $Candidates = @()
    foreach ($Instance in $Found) {
        $Major = ([version]$Instance.installationVersion).Major
        if ($Known.ContainsKey($Major) -and ($VisualStudio -eq 'Auto' -or $Known[$Major] -eq $VisualStudio)) {
            $Candidates += [pscustomobject]@{
                Year    = $Known[$Major]
                Version = [version]$Instance.installationVersion
                Path    = $Instance.installationPath
            }
        }
    }
    if ($Candidates.Count -eq 0) {
        $Wanted = if ($VisualStudio -eq 'Auto') { '2026 or 2022' } else { $VisualStudio }
        throw "Visual Studio $Wanted with the C++ tools was not found. $Help"
    }
    $Vs = $Candidates | Sort-Object Version -Descending | Select-Object -First 1
    $MSBuild = Join-Path $Vs.Path 'MSBuild\Current\Bin\amd64\MSBuild.exe'
    if (-not (Test-Path $MSBuild)) {
        $MSBuild = Join-Path $Vs.Path 'MSBuild\Current\Bin\MSBuild.exe'
    }
    if (-not (Test-Path $MSBuild)) {
        throw "MSBuild was not found in $($Vs.Path)."
    }
    Write-Done "Visual Studio $($Vs.Year) $($Vs.Version) in $($Vs.Path)"
    $Vs | Add-Member -NotePropertyName MSBuild -NotePropertyValue $MSBuild
    return $Vs
}

function Build-RecastDemo($Vs) {
    $Action = "vs$($Vs.Year)"
    Write-Step "RecastDemo ($Action, Release x64)"
    Invoke-Tool (Join-Path $DemoDir 'premake5.exe') @($Action) $DemoDir
    # premake writes .slnx for Visual Studio 2026 and .sln for older versions
    $Solution = Get-ChildItem (Join-Path $DemoDir "Build\$Action") -Filter 'recastnavigation.sln*' | Select-Object -First 1
    if (-not $Solution) {
        throw "premake did not create the solution in $(Join-Path $DemoDir "Build\$Action")."
    }
    # /nr:false: no MSBuild worker processes stay behind after the script
    Invoke-Tool $Vs.MSBuild @($Solution.FullName, '/m', '/nr:false', '/nologo', '/v:minimal', '/p:Configuration=Release', '/p:Platform=x64') $DemoDir
    $Exe = Join-Path $DemoDir 'Bin\RecastDemo.exe'
    if (-not (Test-Path $Exe) -or -not (Test-Path (Join-Path $DemoDir 'Bin\SDL2.dll'))) {
        throw "The build finished, but $Exe or SDL2.dll is missing."
    }
    Write-Done "Built $Exe"
}

function Test-RecastDemo {
    Write-Step 'recastnavigation tests'
    $Bin = Join-Path $DemoDir 'Bin'
    Invoke-Tool (Join-Path $Bin 'Tests.exe') @() $Bin
    Write-Done 'Tests passed'
}

function Find-Engine([string]$UProject) {
    if ($EngineDir) {
        return (Resolve-Path $EngineDir).Path
    }
    $Association = (Get-Content -Raw $UProject | ConvertFrom-Json).EngineAssociation
    $Candidates = @()
    if ($Association) {
        # Source builds are registered by name or GUID
        $Builds = Get-ItemProperty 'HKCU:\Software\Epic Games\Unreal Engine\Builds' -ErrorAction SilentlyContinue
        if ($Builds -and $Builds.PSObject.Properties[$Association]) {
            $Candidates += $Builds.$Association
        }
        # Launcher installs
        $Launcher = Join-Path $env:ProgramData 'Epic\UnrealEngineLauncher\LauncherInstalled.dat'
        if (Test-Path $Launcher) {
            $Candidates += @((Get-Content -Raw $Launcher | ConvertFrom-Json).InstallationList |
                Where-Object { $_.AppName -eq "UE_$Association" } | ForEach-Object { $_.InstallLocation })
        }
        $Registered = Get-ItemProperty "HKLM:\SOFTWARE\EpicGames\Unreal Engine\$Association" -ErrorAction SilentlyContinue
        if ($Registered) {
            $Candidates += $Registered.InstalledDirectory
        }
    }
    $Candidates += Join-Path $env:ProgramFiles 'Epic Games\UE_4.27'
    foreach ($Candidate in $Candidates) {
        if ($Candidate -and (Test-Path (Join-Path $Candidate 'Engine\Build\BatchFiles\Build.bat'))) {
            return (Resolve-Path $Candidate).Path
        }
    }
    throw "Unreal Engine '$Association' was not found. Pass its folder with -EngineDir."
}

function Build-Plugin([string]$UProject) {
    Write-Step 'ServerRecast plugin'
    $UProject = (Resolve-Path $UProject).Path
    if ([IO.Path]::GetExtension($UProject) -ne '.uproject') {
        throw "-Project must be a .uproject file: $UProject"
    }
    $ProjectDir = Split-Path $UProject
    $PluginsDir = (Join-Path $ProjectDir 'Plugins').TrimEnd('\') + '\'
    if (-not ($PluginDir.TrimEnd('\') + '\').StartsWith($PluginsDir, [StringComparison]::OrdinalIgnoreCase)) {
        throw "The plugin is not in the project's Plugins folder. Put ServerRecast into $PluginsDir and run the script from there."
    }

    $Engine = Find-Engine $UProject
    $BuildVersion = Get-Content -Raw (Join-Path $Engine 'Engine\Build\Build.version') | ConvertFrom-Json
    $EngineVersion = "$($BuildVersion.MajorVersion).$($BuildVersion.MinorVersion)"
    if ($EngineVersion -ne '4.27') {
        Write-Warning "This version of ServerRecast is for Unreal Engine 4.27, the project uses $EngineVersion."
    }

    # A C++ project builds its own editor target, a Blueprint-only project the engine's UE4Editor target
    $EditorTarget = Get-ChildItem (Join-Path $ProjectDir 'Source') -Filter '*Editor.Target.cs' -ErrorAction SilentlyContinue | Select-Object -First 1
    $Target = if ($EditorTarget) { $EditorTarget.Name -replace '\.Target\.cs$', '' } else { 'UE4Editor' }
    Write-Host "    Unreal Engine $EngineVersion in $Engine, target $Target"
    Write-Host '    Close the editor of this project first: it locks the plugin binaries.'

    Invoke-Tool (Join-Path $Engine 'Engine\Build\BatchFiles\Build.bat') @($Target, 'Win64', 'Development', "-Project=$UProject", '-WaitMutex')
    Write-Done "Built the plugin for $UProject"
}

try {
    Write-Host "ServerRecast setup in $PluginDir"
    Install-RecastNavigation
    Install-Premake
    Install-Sdl
    $Vs = Find-VisualStudio
    Build-RecastDemo $Vs
    if ($RunTests) {
        Test-RecastDemo
    }
    if ($Project) {
        Build-Plugin $Project
    }
    Write-Host ''
    Write-Host 'Setup finished. RecastDemo is ready: the ServerRecast button in the editor exports the level and opens it.' -ForegroundColor Green
    if (-not $Project) {
        Write-Host 'Open your project in Unreal Engine 4.27 to build the plugin, or run the script again with -Project "<path>\<project>.uproject".'
    }
    exit 0
}
catch {
    Write-Host ''
    Write-Host "Setup failed: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}
