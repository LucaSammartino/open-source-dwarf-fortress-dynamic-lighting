# Run from an x64 VS 2022 prompt. Reads a generated DFHack project without
# editing it. Check the working copy even when the project targets another clone.
param([Parameter(Mandatory)][string]$Project)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
[xml]$xml = Get-Content -LiteralPath $Project -Raw
$release = ($xml.Project.ItemDefinitionGroup | Where-Object Condition -Match 'Release\|x64').ClCompile
if (!$release -or $release.LanguageStandard -ne 'stdcpp20') {
    throw 'Expected the DFHack 53.17-r1 x64 Release project'
}
$flags = @('/nologo','/Zs','/EHsc','/MD','/W3','/WX','/std:c++20')
$flags += $release.AdditionalOptions.Split(' ') | Where-Object { $_ -like '/*' }
$flags += $release.DisableSpecificWarnings.Split(';') | ForEach-Object { "/wd$_" }
$includes = $release.AdditionalIncludeDirectories.Split(';')
# The plugin directories come first, beginning with src. Leave DFHack's
# external dependency directories and generated headers at their original paths.
$oldSrc = $includes[0]
if ((Split-Path $oldSrc -Leaf) -ne 'src') { throw 'Cannot identify the plugin source directory' }
foreach ($dir in $includes) {
    if (!$dir -or $dir.StartsWith('%')) { continue }
    if ($dir -eq $oldSrc -or $dir.StartsWith("$oldSrc\")) {
        $dir = "$root\src" + $dir.Substring($oldSrc.Length)
    }
    $flags += "/I$dir"
}
$flags += $release.PreprocessorDefinitions.Split(';') |
    Where-Object { $_ -and $_ -notlike '%*' } | ForEach-Object { "/D$_" }
$units = Get-ChildItem -LiteralPath "$root\src" -Filter *.cpp -Recurse | ForEach-Object FullName
$cmake = Get-Content -LiteralPath "$root\CMakeLists.txt" -Raw
foreach ($unit in $units) {
    $local = $unit.Substring($root.Length + 1).Replace('\','/')
    if (!$cmake.Contains($local)) { throw "$local missing from CMakeLists.txt" }
}
cl.exe @flags $units
if ($LASTEXITCODE) { throw 'Plugin syntax check failed' }
"Checked $($units.Count) plugin translation units"
