param([Parameter(Mandatory=$true)][string]$AppDir)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path $AppDir).Path
$exe = Join-Path $root 'openssl.exe'
$config = Join-Path $root 'camrelay-openssl.cnf'
$license = Join-Path $root 'OpenSSL-LICENSE.txt'
foreach ($file in @($exe, $config, $license)) {
    if (!(Test-Path $file -PathType Leaf)) { throw "Missing bundled file: $file" }
}
$work = Join-Path ([IO.Path]::GetTempPath()) ([Guid]::NewGuid().ToString())
New-Item -ItemType Directory -Path $work | Out-Null
$previousPath = $env:PATH
$previousConf = $env:OPENSSL_CONF
$previousModules = $env:OPENSSL_MODULES
$previousInclude = $env:OPENSSL_CONF_INCLUDE
Push-Location $work
try {
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    $env:OPENSSL_CONF = $config
    Remove-Item Env:OPENSSL_MODULES, Env:OPENSSL_CONF_INCLUDE -ErrorAction SilentlyContinue
    $version = & $exe version
    if ($LASTEXITCODE -ne 0 -or $version -notmatch '^OpenSSL 3\.') { throw "Unexpected OpenSSL runtime: $version" }
    Write-Host $version
    & $exe req -x509 -newkey rsa:2048 -sha256 -nodes -days 365 -keyout key.pem -out cert.pem -subj /CN=CamRelay -config $config
    if ($LASTEXITCODE -ne 0) { throw 'Certificate generation failed' }
    & $exe x509 -in cert.pem -noout -subject
    if ($LASTEXITCODE -ne 0) { throw 'Certificate validation failed' }
    & $exe pkey -in key.pem -check -noout
    if ($LASTEXITCODE -ne 0) { throw 'Private key validation failed' }
} finally {
    Pop-Location
    $env:PATH = $previousPath
    $env:OPENSSL_CONF = $previousConf
    $env:OPENSSL_MODULES = $previousModules
    $env:OPENSSL_CONF_INCLUDE = $previousInclude
    Remove-Item -LiteralPath $work -Recurse -Force
}
