$ErrorActionPreference = "Stop"

$CMAKE_PRESET = $env:CMAKE_PRESET
if (-not $CMAKE_PRESET) {
    Write-Error "CMAKE_PRESET is not set."
    exit 1
}

$BUILD_DIR = "build-$CMAKE_PRESET"
$ARTIFACTS_DIR = Join-Path $env:GITHUB_WORKSPACE "artifacts"

if (-not (Test-Path $ARTIFACTS_DIR)) {
    Write-Host "Creating artifacts directory: $ARTIFACTS_DIR"
    New-Item -ItemType Directory -Path $ARTIFACTS_DIR | Out-Null
}

Write-Host "Packaging project..."
& cmake --build $BUILD_DIR --target package --config Release
if ($LASTEXITCODE -ne 0) {
    Write-Error "CMake packaging failed with exit code $LASTEXITCODE."
    exit $LASTEXITCODE
}

# CPack's NSIS generator always requests admin and installs machine-wide. Patch the generated
# script so the installer runs as a normal user and installs under %LOCALAPPDATA%. This is what
# lets the in-app updater install a new build without a UAC prompt.
$nsi = Get-ChildItem -Path $BUILD_DIR -Recurse -Filter "project.nsi" -File |
    Where-Object { $_.FullName -match "_CPack_Packages" } |
    Select-Object -First 1

if (-not $nsi) {
    Write-Error "Could not find the generated NSIS script; the installer would still require admin rights."
    exit 1
}

Write-Host "Patching $($nsi.FullName) for a per-user install..."

$content = Get-Content -LiteralPath $nsi.FullName -Raw
$content = $content -replace 'RequestExecutionLevel admin', 'RequestExecutionLevel user'
$content = $content -replace '(?m)^\s*SetShellVarContext all\s*$', 'SetShellVarContext current'
$content = $content -replace '\$PROGRAMFILES64\\zhongting', '$LOCALAPPDATA\zhongting'
$content = $content -replace '\$PROGRAMFILES\\zhongting', '$LOCALAPPDATA\zhongting'

$outFileMatch = [regex]::Match($content, '(?m)^\s*OutFile\s+"?([^"]+?)"?\s*$')
if (-not $outFileMatch.Success) {
    Write-Error "Could not read the installer output path from the NSIS script."
    exit 1
}
$builtInstaller = $outFileMatch.Groups[1].Value.Trim()

# Windows only shows a size in "Installed apps" when the uninstall key carries EstimatedSize.
# CPack never writes it, so compute it from the staging payload and inject it into the script.
$stagingName = [System.IO.Path]::GetFileNameWithoutExtension($builtInstaller)
$stagingDir = Join-Path $nsi.Directory $stagingName
$estimatedSizeKb = 0
if (Test-Path -LiteralPath $stagingDir) {
    $estimatedSizeKb = [int]((Get-ChildItem -LiteralPath $stagingDir -Recurse -File | Measure-Object -Property Length -Sum).Sum / 1KB)
}
$content = "!define ZHONGTING_ESTIMATED_SIZE_KB $estimatedSizeKb`r`n" + $content
$content = $content -replace 'WriteUninstaller "\$INSTDIR\\Uninstall\.exe"', ('WriteUninstaller "$INSTDIR\Uninstall.exe"' + "`r`n" + '  WriteRegDWORD SHCTX "Software\Microsoft\Windows\CurrentVersion\Uninstall\zhongting" "EstimatedSize" ${ZHONGTING_ESTIMATED_SIZE_KB}')
Set-Content -LiteralPath $nsi.FullName -Value $content -Encoding utf8BOM -NoNewline

$makensis = (Get-Command makensis -ErrorAction SilentlyContinue).Source
if (-not $makensis) {
    $makensis = "C:\Program Files (x86)\NSIS\makensis.exe"
}

Write-Host "Rebuilding installer with $makensis..."
& $makensis $nsi.FullName
if ($LASTEXITCODE -ne 0) {
    Write-Error "makensis failed with exit code $LASTEXITCODE."
    exit $LASTEXITCODE
}

# makensis writes straight into the CPack staging folder, so put the rebuilt installer where
# cpack originally left it before the artifacts are collected.
Copy-Item -LiteralPath $builtInstaller -Destination (Join-Path $BUILD_DIR (Split-Path $builtInstaller -Leaf)) -Force

Write-Host "Moving packages to $ARTIFACTS_DIR..."
$packageTypes = "*.zip", "*.exe"
foreach ($type in $packageTypes) {
    Get-ChildItem -Path $BUILD_DIR -Filter $type -File | Move-Item -Destination $ARTIFACTS_DIR -Force
}

# The in-app updater verifies the download against this list before running the installer.
$checksumLines = foreach ($file in Get-ChildItem -Path $ARTIFACTS_DIR -File | Where-Object { $_.Extension -in ".exe", ".zip" }) {
    $hash = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $($file.Name)"
}
$checksumLines | Set-Content -LiteralPath (Join-Path $ARTIFACTS_DIR "checksums.txt") -Encoding utf8

Write-Host "All packages have been moved to $ARTIFACTS_DIR"
