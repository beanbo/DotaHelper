param(
    [switch]$SkipCompile,
    [ValidatePattern('^[0-9a-fA-F]{40}$')][string]$SigningThumbprint,
    [uri]$TimestampUrl
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

function Protect-ReleaseFile([string]$File) {
    if (!$SigningThumbprint) { return }
    $signArgs = @('sign', '/fd', 'SHA256', '/sha1', $SigningThumbprint)
    if ($TimestampUrl) { $signArgs += @('/tr', $TimestampUrl.AbsoluteUri, '/td', 'SHA256') }
    & (Join-Path $root 'native/tools/msvc.cmd') signtool.exe @signArgs $File
    if ($LASTEXITCODE) { throw "Signing failed for $File" }
    $signature = Get-AuthenticodeSignature -LiteralPath $File
    if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Thumbprint -ne $SigningThumbprint) {
        throw "Unexpected publisher signature for $File"
    }
}

Push-Location $root
try {
    if (!$SkipCompile) {
        $psHost = if (Get-Command pwsh -ErrorAction SilentlyContinue) { 'pwsh' } else { 'powershell' }
        & $psHost -NoProfile -File native/build.ps1 -Config Release
        if ($LASTEXITCODE) { throw 'Native build failed' }
    }

    & python -X utf8 -m tools.prepare_bundle --ensure
    if ($LASTEXITCODE) { throw 'Game data preparation failed. Check the Dota 2 installation and Pillow.' }
    $bundleId = (Get-Content -Raw -LiteralPath 'build/game-bundles/current.txt').Trim()
    if ($bundleId -notmatch '^[0-9a-f]{64}$') { throw 'Invalid bundle identifier' }

    $compiler = Join-Path $env:LOCALAPPDATA 'Programs/Inno Setup 6/ISCC.exe'
    if (!(Test-Path -LiteralPath $compiler)) { $compiler = (Get-Command ISCC.exe -ErrorAction Stop).Source }
    Protect-ReleaseFile (Join-Path $root 'native/build/Release/DotaHelper.exe')
    & $compiler "/DBundleID=$bundleId" packaging/DotaHelper.iss
    if ($LASTEXITCODE) { throw 'Installer compilation failed' }
    Protect-ReleaseFile (Join-Path $root 'dist/installer/DotaHelperSetup.exe')
} finally {
    Pop-Location
}
