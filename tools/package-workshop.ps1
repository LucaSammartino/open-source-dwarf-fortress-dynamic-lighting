# Put the Steam Workshop mod folder together in dist\workshop\df_lighting.
#   powershell -ExecutionPolicy Bypass -File tools\package-workshop.ps1 -Dll <path to dflight.plug.dll>
param(
    [Parameter(Mandatory)][string]$Dll,
    [string]$DFHackVersion = '53.17-r1'
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot
$out = Join-Path $repo 'dist\workshop\df_lighting'
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory -Force "$out\plugin\win64", "$out\plugin\data\icons", "$out\scripts_modinstalled" | Out-Null
Copy-Item "$repo\mod\info.txt", "$repo\mod\graphics", "$repo\mod\objects" $out -Recurse
Copy-Item "$repo\workshop\preview.png", "$repo\LICENSE" $out
Copy-Item "$repo\workshop\dflight-install.lua" "$out\scripts_modinstalled"
Copy-Item $Dll "$out\plugin\win64\dflight.plug.dll"
Copy-Item "$repo\data\chandelier.png" "$out\plugin\data"
Copy-Item "$repo\data\icons\*.png" "$out\plugin\data\icons"
Set-Content "$out\plugin\manifest.txt" "dfhack=$DFHackVersion" -Encoding ascii
"packaged $out"
