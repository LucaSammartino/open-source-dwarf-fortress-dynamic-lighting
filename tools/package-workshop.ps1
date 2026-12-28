# Put the Steam Workshop mod folder together in dist\workshop\df_lighting.
#   powershell -ExecutionPolicy Bypass -File tools\package-workshop.ps1 -Dll <path to dflight.plug.dll>
param(
    [Parameter(Mandatory)][string]$Dll,
    [string]$DFHackVersion = '53.18-r1',
    [string]$LinuxPlugin
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot
$info = Get-Content -LiteralPath "$repo\mod\info.txt"
foreach ($token in '[ID:df_lighting_fixtures]', '[STEAM_FILE_ID:3854490667]') {
    if ($info -cnotcontains $token) { throw "Missing $token in mod/info.txt" }
}
$description = @($info -cmatch '^\[STEAM_DESCRIPTION:')
if ($description.Count -ne 1 -or $description[0] -cnotmatch '^\[STEAM_DESCRIPTION:[^:\]]+\]$') {
    throw 'Expected one STEAM_DESCRIPTION without embedded colons'
}
if ($DFHackVersion -notmatch '^[a-zA-Z0-9._+-]+$') { throw 'Invalid DFHack version' }
if (!(Test-Path -LiteralPath $Dll -PathType Leaf) -or !(Get-Item -LiteralPath $Dll).Length) {
    throw "Missing or empty plugin file $Dll"
}

if ($PSBoundParameters.ContainsKey('LinuxPlugin') -and
    (!$LinuxPlugin -or !(Test-Path -LiteralPath $LinuxPlugin -PathType Leaf) -or !(Get-Item -LiteralPath $LinuxPlugin).Length)) {
    throw "Missing or empty Linux plugin file $LinuxPlugin"
}

# Build beside the current package so a failed copy leaves it intact.
$parent = Join-Path $repo 'dist\workshop'
foreach ($dir in (Join-Path $repo 'dist'), $parent, (Join-Path $parent 'df_lighting')) {
    if ((Test-Path -LiteralPath $dir) -and
        ((Get-Item -LiteralPath $dir -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Refusing to replace linked directory $dir"
    }
}
$live = Join-Path $parent 'df_lighting'
$previous = Join-Path $parent 'df_lighting.previous'
if (Test-Path -LiteralPath $previous) { throw "Check previous package at $previous before retrying" }
$out = Join-Path $parent ("stage-" + [guid]::NewGuid())
New-Item -ItemType Directory -Force "$out\plugin\win64", "$out\plugin\data\icons", "$out\scripts_modinstalled\gui" | Out-Null
Copy-Item "$repo\mod\info.txt", "$repo\mod\graphics", "$repo\mod\objects" $out -Recurse
Copy-Item "$repo\workshop\preview.png", "$repo\LICENSE" $out
Copy-Item "$repo\workshop\dflight-install.lua" "$out\scripts_modinstalled"
Copy-Item "$repo\workshop\gui\dflight.lua" "$out\scripts_modinstalled\gui"
Copy-Item "$repo\workshop\dflight-uninstall.lua" "$out\plugin\dflight-uninstall.lua"
Copy-Item -LiteralPath $Dll -Destination "$out\plugin\win64\dflight.plug.dll"
if ($LinuxPlugin) {
    New-Item -ItemType Directory "$out\plugin\linux64" | Out-Null
    Copy-Item -LiteralPath $LinuxPlugin -Destination "$out\plugin\linux64\dflight.plug.so"
}
Copy-Item "$repo\data\chandelier.png" "$out\plugin\data"
$icons = 'LIGHTING','STAND_TORCH','COPPER_TORCH','IRON_TORCH','TIN_TORCH','CHANDELIER','IRON_CHANDELIER','CAMPFIRE','LANTERN'
foreach ($prefix in '','COPPER_','IRON_','TIN_') {
    foreach ($side in 'N','S','E','W') {
        $icons += "${prefix}WALL_TORCH_$side"
    }
}
foreach ($id in $icons) {
    Copy-Item -LiteralPath "$repo\data\icons\DFL_$id.png" -Destination "$out\plugin\data\icons"
}
Set-Content "$out\plugin\manifest.txt" "dfhack=$DFHackVersion" -Encoding ascii
if (Test-Path -LiteralPath $live) { Rename-Item -LiteralPath $live -NewName 'df_lighting.previous' }
try {
    Rename-Item -LiteralPath $out -NewName 'df_lighting'
} catch {
    if (Test-Path -LiteralPath $previous) { Rename-Item -LiteralPath $previous -NewName 'df_lighting' }
    throw
}
if (Test-Path -LiteralPath $previous) {
    $resolved = (Resolve-Path -LiteralPath $previous).ProviderPath
    if ($resolved -ne [IO.Path]::GetFullPath("$repo\dist\workshop\df_lighting.previous")) {
        throw "Unexpected backup path $resolved"
    }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
"packaged $live"
