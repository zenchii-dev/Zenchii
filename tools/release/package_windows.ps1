# SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
# SPDX-License-Identifier: GPL-3.0-or-later

# Source-controlled wrapper-less Windows ZIP recipe. It stages a disposable copy, deploys Qt
# runtime files there, verifies shipping/prohibited files, and writes a SHA-256 sidecar. It never
# signs or publishes the archive.

[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)] [string] $BinDir,
    [Parameter(Mandatory = $true)] [string] $SourceDir,
    [Parameter(Mandatory = $true)] [string] $QtDir,
    [Parameter(Mandatory = $true)] [string] $OutputZip,
    [string] $FlyHighLicenseDir = '',
    [string] $SymbolsDir = ''
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem

function Assert-File([string] $path, [string] $description) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "$description was not found: $path"
    }
}

$BinDir = (Resolve-Path -LiteralPath $BinDir).Path
$SourceDir = (Resolve-Path -LiteralPath $SourceDir).Path
$QtDir = (Resolve-Path -LiteralPath $QtDir).Path
$windeployqt = Join-Path $QtDir 'bin/windeployqt.exe'
Assert-File $windeployqt 'windeployqt.exe'

$requiredFromBin = @(
    'Zenchii.exe',
    'zenchii-updater.exe',
    'flyhigh.dll',
    'dxcompiler.dll',
    'dxil.dll',
    'qt.conf'
)
foreach ($name in $requiredFromBin) {
    Assert-File (Join-Path $BinDir $name) "Required binary $name"
}

$requiredFromSource = @(
    'LICENSE.txt',
    'THIRD_PARTY_NOTICES.md',
    'docs/user/README.md',
    '.reuse/dep5'
)
foreach ($relative in $requiredFromSource) {
    Assert-File (Join-Path $SourceDir $relative) "Required source file $relative"
}

if ([string]::IsNullOrWhiteSpace($FlyHighLicenseDir)) {
    $licenseCandidates = @(
        (Join-Path $SourceDir 'licenses/flyhigh'),
        (Join-Path $SourceDir 'externals/flyhigh/licenses'),
        (Join-Path $BinDir 'licenses/flyhigh')
    )
    foreach ($candidate in $licenseCandidates) {
        if ((Test-Path -LiteralPath (Join-Path $candidate 'LICENSE') -PathType Leaf) -and
            (Test-Path -LiteralPath (Join-Path $candidate 'NOTICE') -PathType Leaf)) {
            $FlyHighLicenseDir = $candidate
            break
        }
    }
}
if ([string]::IsNullOrWhiteSpace($FlyHighLicenseDir)) {
    throw 'FlyHigh LICENSE and NOTICE were not found. Provide -FlyHighLicenseDir with the audited files.'
}
$FlyHighLicenseDir = (Resolve-Path -LiteralPath $FlyHighLicenseDir).Path
Assert-File (Join-Path $FlyHighLicenseDir 'LICENSE') 'FlyHigh LICENSE'
Assert-File (Join-Path $FlyHighLicenseDir 'NOTICE') 'FlyHigh NOTICE'

$outputDir = Split-Path -Parent $OutputZip
if (-not (Test-Path -LiteralPath $outputDir)) {
    New-Item -ItemType Directory -Force -Path $outputDir | Out-Null
}
$stage = Join-Path $outputDir ('.zenchii-package-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $stage | Out-Null

try {
    if (-not [string]::IsNullOrWhiteSpace($SymbolsDir)) {
        New-Item -ItemType Directory -Force -Path $SymbolsDir | Out-Null
        Get-ChildItem -LiteralPath $BinDir -Recurse -File -Filter '*.pdb' | ForEach-Object {
            $relative = $_.FullName.Substring($BinDir.Length).TrimStart([char]'\', [char]'/')
            $destination = Join-Path $SymbolsDir $relative
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $destination) | Out-Null
            Copy-Item -LiteralPath $_.FullName -Destination $destination -Force
        }
    }

    $excludedTopLevel = @(
        'update_checker_tests.exe',
        'update_checker_tests.pdb',
        'app_update_health_helper.exe',
        'app_update_health_helper.pdb',
        'zenchii-updater-test.exe',
        'zenchii-updater-test.pdb',
        'zenchii-update-sign.exe',
        'zenchii-update-sign.pdb'
    )
    Get-ChildItem -LiteralPath $BinDir -Force | Where-Object { $_.Name -notin $excludedTopLevel } | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination $stage -Recurse -Force
    }

    & $windeployqt --release --no-translations (Join-Path $stage 'Zenchii.exe')
    if ($LASTEXITCODE -ne 0) {
        throw "windeployqt failed with exit code $LASTEXITCODE"
    }

    Copy-Item -LiteralPath (Join-Path $SourceDir 'dist/nx2_switches.txt') -Destination (Join-Path $stage 'nx2_switches.txt') -Force
    Copy-Item -LiteralPath (Join-Path $SourceDir 'dist/qt_themes') -Destination (Join-Path $stage 'qt_themes') -Recurse -Force
    Copy-Item -LiteralPath (Join-Path $SourceDir 'LICENSE.txt') -Destination (Join-Path $stage 'LICENSE.txt') -Force
    Copy-Item -LiteralPath (Join-Path $SourceDir 'THIRD_PARTY_NOTICES.md') -Destination (Join-Path $stage 'THIRD_PARTY_NOTICES.md') -Force
    New-Item -ItemType Directory -Force -Path (Join-Path $stage 'docs/user') | Out-Null
    Copy-Item -LiteralPath (Join-Path $SourceDir 'docs/user/README.md') -Destination (Join-Path $stage 'docs/user/README.md') -Force
    New-Item -ItemType Directory -Force -Path (Join-Path $stage 'licenses/flyhigh') | Out-Null
    Copy-Item -LiteralPath (Join-Path $FlyHighLicenseDir 'LICENSE') -Destination (Join-Path $stage 'licenses/flyhigh/LICENSE') -Force
    Copy-Item -LiteralPath (Join-Path $FlyHighLicenseDir 'NOTICE') -Destination (Join-Path $stage 'licenses/flyhigh/NOTICE') -Force
    New-Item -ItemType Directory -Force -Path (Join-Path $stage 'licenses/reuse') | Out-Null
    Copy-Item -LiteralPath (Join-Path $SourceDir '.reuse/dep5') -Destination (Join-Path $stage 'licenses/reuse/dep5') -Force

    Get-ChildItem -LiteralPath $stage -Recurse -File -Filter '*.pdb' | Remove-Item -Force
    $forbiddenNames = @(
        'flyhighfg.bin', 'flyhighfg.json', 'graph.json', 'models.json', 'WEIGHTS_LICENSE.md',
        'update_checker_tests.exe', 'app_update_health_helper.exe', 'zenchii-updater-test.exe',
        'zenchii-update-sign.exe'
    )
    $forbidden = Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object {
        $_.Name -in $forbiddenNames -or $_.Name -like 'GFSDK_*' -or $_.Extension -eq '.pdb'
    }
    if ($forbidden) {
        throw ('Prohibited files in package stage: ' + (($forbidden | ForEach-Object { $_.FullName }) -join ', '))
    }
    if (Test-Path -LiteralPath (Join-Path $stage 'user')) {
        throw 'Package stage contains a user/ directory; persistent user data must never ship.'
    }

    $requiredInStage = $requiredFromBin + @(
        'licenses/flyhigh/LICENSE', 'licenses/flyhigh/NOTICE', 'licenses/reuse/dep5',
        'LICENSE.txt', 'THIRD_PARTY_NOTICES.md', 'docs/user/README.md', 'nx2_switches.txt'
    )
    foreach ($relative in $requiredInStage) {
        Assert-File (Join-Path $stage $relative) "Required staged file $relative"
    }

    if (Test-Path -LiteralPath $OutputZip) {
        Remove-Item -LiteralPath $OutputZip -Force
    }
    Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $OutputZip -CompressionLevel Optimal -Force

    $archive = [System.IO.Compression.ZipFile]::OpenRead($OutputZip)
    try {
        $entries = @($archive.Entries | ForEach-Object { $_.FullName.Replace([char]'\', [char]'/') })
        if ('Zenchii.exe' -notin $entries) {
            throw 'Release ZIP does not contain Zenchii.exe at its root.'
        }
        if ($entries | Where-Object { $_ -like '*/Zenchii.exe' }) {
            throw 'Release ZIP contains Zenchii.exe inside a wrapper directory.'
        }
        foreach ($relative in $requiredInStage) {
            if ($relative -notin $entries) {
                throw "Release ZIP is missing $relative"
            }
        }
    }
    finally {
        $archive.Dispose()
    }

    $hash = (Get-FileHash -LiteralPath $OutputZip -Algorithm SHA256).Hash.ToLowerInvariant()
    $sidecar = "$hash  $([System.IO.Path]::GetFileName($OutputZip))`n"
    [System.IO.File]::WriteAllText($OutputZip + '.sha256', $sidecar)

    Write-Host "Packaged $OutputZip"
    Write-Host "SHA-256: $hash"
}
finally {
    if (Test-Path -LiteralPath $stage) {
        Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue
    }
}
