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

$Dist = Join-Path $Root "dist"
New-Item -ItemType Directory -Force -Path $Dist | Out-Null

Push-Location $Root
try {
    Write-Host "Using $(& $GoBin version)" -ForegroundColor Cyan

    Write-Host "`n[1/3] Building Windows Desktop App (dist\SENTRYweb.exe — GUI + Bandeja + Icone)..." -ForegroundColor Yellow
    $env:CGO_ENABLED = "0"
    $env:GOOS = "windows"
    $env:GOARCH = "amd64"
    Remove-Item Env:GOARM -ErrorAction SilentlyContinue
    & $GoBin build -trimpath -ldflags="-H=windowsgui -s -w" -o (Join-Path $Dist "SENTRYweb.exe") .
    Remove-Item (Join-Path $Dist "sentryweb-windows-amd64.exe") -Force -ErrorAction SilentlyContinue

    Write-Host "[2/3] Building Raspberry Pi 3 32-bit (linux/arm GOARM=7)..." -ForegroundColor Yellow
    $env:CGO_ENABLED = "0"
    $env:GOOS = "linux"
    $env:GOARCH = "arm"
    $env:GOARM = "7"
    & $GoBin build -trimpath -ldflags="-s -w" -o (Join-Path $Dist "sentryweb-linux-armv7") .

    Write-Host "[3/3] Building Raspberry Pi 3 64-bit (linux/arm64)..." -ForegroundColor Yellow
    $env:CGO_ENABLED = "0"
    $env:GOOS = "linux"
    $env:GOARCH = "arm64"
    Remove-Item Env:GOARM -ErrorAction SilentlyContinue
    & $GoBin build -trimpath -ldflags="-s -w" -o (Join-Path $Dist "sentryweb-linux-arm64") .

    Write-Host "`nBuild concluido com sucesso!" -ForegroundColor Green
    Get-ChildItem $Dist | Select-Object Name, @{Name="SizeMB";Expression={[math]::Round($_.Length/1MB, 2)}} | Format-Table -AutoSize
} finally {
    Pop-Location
}
