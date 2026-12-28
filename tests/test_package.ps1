# Uses a private staging tree, a dummy DLL and Python with Pillow.
param([string]$Lua)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$work = Join-Path $root ("build-tests\package-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $work -Force | Out-Null
foreach ($name in 'mod','data','tools','workshop','LICENSE') {
    Copy-Item -LiteralPath "$root\$name" -Destination $work -Recurse
}
$info = "$work\mod\info.txt"
$before = (Get-FileHash -LiteralPath $info).Hash
$dll = "$work\dummy.dll"
$package = "$work\tools\package-workshop.ps1"
$out = "$work\dist\workshop\df_lighting"
foreach ($version in 'old','new') {
    Set-Content -LiteralPath $dll -Value $version
    & $package -Dll $dll
    if ((Get-Content "$out\plugin\win64\dflight.plug.dll") -ne $version -or
        (Get-Content "$out\plugin\manifest.txt") -ne 'dfhack=53.18-r1' -or
        (Get-FileHash "$out\info.txt").Hash -ne $before -or
        @(Get-ChildItem "$out\plugin\data\icons\*.png").Count -ne 23 -or
        !(Test-Path "$out\scripts_modinstalled\dflight-install.lua") -or
        !(Test-Path "$out\scripts_modinstalled\gui\dflight.lua") -or
        !(Test-Path "$out\plugin\dflight-uninstall.lua") -or
        (Test-Path "$out\scripts_modinstalled\dflight-uninstall.lua")) { throw 'Invalid package' }
}
if (Test-Path "$out\plugin\linux64") { throw 'Unexpected Linux plugin' }
$so = "$work\dummy.so"
foreach ($problem in 'missing','empty') {
    if ($problem -eq 'empty') { New-Item -ItemType File -Path $so | Out-Null }
    $rejected = $false
    try { & $package -Dll $dll -LinuxPlugin $so } catch { $rejected = $true }
    if (!$rejected) { throw "Accepted $problem Linux plugin" }
}
Set-Content -LiteralPath $so -Value 'linux'
& $package -Dll $dll -LinuxPlugin $so
if ((Get-Content "$out\plugin\linux64\dflight.plug.so") -ne 'linux' -or
    (Get-Content "$out\plugin\win64\dflight.plug.dll") -ne 'new') { throw 'Invalid dual package' }
$fresh = "$work\generated\mod"
New-Item -ItemType Directory -Path $fresh -Force | Out-Null
Copy-Item -LiteralPath "$work\mod\make_art.py", $info -Destination $fresh
python -B "$fresh\make_art.py"
if ($LASTEXITCODE -or (Get-FileHash -LiteralPath "$fresh\info.txt").Hash -ne $before) { throw 'Art regeneration failed' }
python -B "$PSScriptRoot\test_fixtures.py" $out "$work\generated"
if ($LASTEXITCODE) { throw 'Fixture validation failed' }
if ($Lua) {
    $exe = (Resolve-Path -LiteralPath $Lua).ProviderPath
    $target = "$work\fake-target"
    New-Item -ItemType Directory -Path "$target\plugins","$target\data\dflight\icons","$target\scripts\gui" -Force | Out-Null
    $locked = "$target\plugins\dflight.plug.dll"
    [IO.File]::WriteAllText("$target\test-only", 'dummy')
    [IO.File]::WriteAllText($locked, 'old')
    [IO.File]::WriteAllText("$target\data\dflight\source.txt", 'previous')
    [IO.File]::WriteAllText("$target\data\dflight\chandelier.png", 'old')
    Push-Location -LiteralPath $work
    try {
        $handle = [IO.File]::Open($locked, 'Open', 'Read', 'Read')
        try {
            & $exe "$PSScriptRoot\test_install_disk.lua" locked
            if ($LASTEXITCODE) { throw 'Locked update failed' }
        } finally {
            $handle.Dispose()
        }
        foreach ($mode in 'update','repeat') {
            & $exe "$PSScriptRoot\test_install_disk.lua" $mode
            if ($LASTEXITCODE) { throw "Disk installer $mode failed" }
        }
        [IO.File]::WriteAllText("$target\plugins\dflight.plug.so", 'old')
        foreach ($mode in 'update','repeat') {
            & $exe "$PSScriptRoot\test_install_disk.lua" $mode linux
            if ($LASTEXITCODE) { throw "Linux disk installer $mode failed" }
        }
    } finally {
        Pop-Location
    }
}
foreach ($problem in 'missing input','missing icon','bad metadata') {
    $inputPath = $dll
    switch ($problem) {
        'missing input' { $inputPath = "$work\absent.dll" }
        'missing icon' { Rename-Item "$work\data\icons\DFL_TIN_WALL_TORCH_W.png" 'hidden.png' }
        'bad metadata' {
            Rename-Item "$work\data\icons\hidden.png" 'DFL_TIN_WALL_TORCH_W.png'
            (Get-Content $info) -replace 'STEAM_DESCRIPTION:', 'STEAM_DESCRIPTION:oops:' | Set-Content $info
        }
    }
    $rejected = $false
    try { & $package -Dll $inputPath } catch { $rejected = $true }
    if (!$rejected -or (Get-Content "$out\plugin\win64\dflight.plug.dll") -ne 'new') {
        throw "Did not preserve previous package on $problem"
    }
}
'Packaging tests passed'
