param(
    [string]$Port = "8080",
    [string]$Library = ""
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$Toolchain = Join-Path $Root ".toolchain"
$LocalGo = Join-Path $Toolchain "go\bin\go.exe"

if (Test-Path $LocalGo) {
    $env:GOROOT = Join-Path $Toolchain "go"
    $env:GOPATH = Join-Path $Toolchain "gopath"
    $env:GOCACHE = Join-Path $Toolchain "gocache"
    $env:PATH = "$(Join-Path $Toolchain 'go\bin');$env:PATH"
    $GoBin = $LocalGo
} else {
    $GoBin = "go"
}

$Bin = Join-Path $Root "dist\SENTRYweb.exe"
New-Item -ItemType Directory -Force -Path (Join-Path $Root "dist") | Out-Null

Push-Location $Root
try {
    $env:CGO_ENABLED = "0"
    & $GoBin build -trimpath -ldflags="-H=windowsgui -s -w" -o $Bin .
    $argsList = @("-port", $Port, "-data", (Join-Path $Root "data"))
    if ($Library -ne "") {
        $argsList += @("-library", $Library)
    }
    Write-Host "Starting SENTRYweb (System Tray) at http://localhost:$Port ..." -ForegroundColor Cyan
    Start-Process -FilePath $Bin -ArgumentList $argsList
} finally {
    Pop-Location
}
