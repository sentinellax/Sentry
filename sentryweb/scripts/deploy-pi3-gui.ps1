Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing

$Root = Split-Path -Parent $PSScriptRoot
$ConfigPath = Join-Path $PSScriptRoot "pi3-config.json"
$Toolchain = Join-Path $Root ".toolchain"
$LocalGo = Join-Path $Toolchain "go\bin\go.exe"

# Default config
$cfg = @{
    ip      = "192.168.0.150"
    user    = "pi"
    arch    = "arm64"
    mode    = "docker"
    libPath = "/DATA/Media/Mangas"
    dataDir = "/DATA/AppData/sentryweb"
    port    = "8080"
}
if (Test-Path $ConfigPath) {
    try {
        $loaded = Get-Content $ConfigPath -Raw | ConvertFrom-Json
        foreach ($k in @("ip","user","arch","mode","libPath","dataDir","port")) {
            if ($loaded.$k) { $cfg[$k] = [string]$loaded.$k }
        }
    } catch {}
}

# OLED Dark Theme Colors (SENTRYdroid palette)
$cBg      = [System.Drawing.Color]::FromArgb(10, 12, 16)
$cCard    = [System.Drawing.Color]::FromArgb(18, 21, 28)
$cBorder  = [System.Drawing.Color]::FromArgb(40, 48, 60)
$cCyan    = [System.Drawing.Color]::FromArgb(0, 229, 255)
$cText    = [System.Drawing.Color]::FromArgb(248, 250, 252)
$cMuted   = [System.Drawing.Color]::FromArgb(148, 163, 184)
$cGreen   = [System.Drawing.Color]::FromArgb(16, 185, 129)

$form = New-Object System.Windows.Forms.Form
$form.Text = "SENTRYweb — Deploy & Atualizador Rapido (Raspberry Pi 3)"
$form.Size = New-Object System.Drawing.Size(600, 560)
$form.StartPosition = "CenterScreen"
$form.BackColor = $cBg
$form.ForeColor = $cText
$form.Font = New-Object System.Drawing.Font("Segoe UI", 9.5)
$form.FormBorderStyle = "FixedDialog"
$form.MaximizeBox = $false

$lblHeader = New-Object System.Windows.Forms.Label
$lblHeader.Text = "SENTRYweb — Atualizador Rapido para Raspberry Pi 3 / CasaOS"
$lblHeader.Font = New-Object System.Drawing.Font("Segoe UI", 12, [System.Drawing.FontStyle]::Bold)
$lblHeader.ForeColor = $cCyan
$lblHeader.Location = New-Object System.Drawing.Point(18, 14)
$lblHeader.AutoSize = $true
$form.Controls.Add($lblHeader)

$lblSub = New-Object System.Windows.Forms.Label
$lblSub.Text = "Compila no Windows (~4s), envia via SSH/SCP e atualiza o container no Pi 3 sem perder seus dados."
$lblSub.ForeColor = $cMuted
$lblSub.Font = New-Object System.Drawing.Font("Segoe UI", 8.5)
$lblSub.Location = New-Object System.Drawing.Point(18, 40)
$lblSub.AutoSize = $true
$form.Controls.Add($lblSub)

function Add-Field($labelText, $defaultVal, $x, $y, $w) {
    $l = New-Object System.Windows.Forms.Label
    $l.Text = $labelText
    $l.ForeColor = $cMuted
    $l.Font = New-Object System.Drawing.Font("Segoe UI", 8.5, [System.Drawing.FontStyle]::Bold)
    $l.Location = New-Object System.Drawing.Point($x, $y)
    $l.AutoSize = $true
    $form.Controls.Add($l)

    $t = New-Object System.Windows.Forms.TextBox
    $t.Text = $defaultVal
    $t.Location = New-Object System.Drawing.Point($x, ($y + 18))
    $t.Size = New-Object System.Drawing.Size($w, 26)
    $t.BackColor = $cCard
    $t.ForeColor = $cText
    $t.BorderStyle = "FixedSingle"
    $form.Controls.Add($t)
    return $t
}

$txtIp   = Add-Field "IP do Raspberry Pi 3:" $cfg.ip 18 70 185
$txtUser = Add-Field "Usuario SSH:" $cfg.user 215 70 115
$txtPort = Add-Field "Porta Web:" $cfg.port 342 70 70

# Arch selector
$lblArch = New-Object System.Windows.Forms.Label
$lblArch.Text = "Arquitetura Pi 3:"
$lblArch.ForeColor = $cMuted
$lblArch.Font = New-Object System.Drawing.Font("Segoe UI", 8.5, [System.Drawing.FontStyle]::Bold)
$lblArch.Location = New-Object System.Drawing.Point(424, 70)
$lblArch.AutoSize = $true
$form.Controls.Add($lblArch)

$cmbArch = New-Object System.Windows.Forms.ComboBox
$cmbArch.DropDownStyle = "DropDownList"
$cmbArch.Items.AddRange(@("arm64", "armv7"))
$cmbArch.SelectedItem = if ($cfg.arch -eq "armv7") { "armv7" } else { "arm64" }
$cmbArch.Location = New-Object System.Drawing.Point(424, 88)
$cmbArch.Size = New-Object System.Drawing.Size(140, 26)
$cmbArch.BackColor = $cCard
$cmbArch.ForeColor = $cText
$form.Controls.Add($cmbArch)

$txtLib  = Add-Field "Pasta dos Mangas no Pi 3 (montada :ro):" $cfg.libPath 18 126 268
$txtData = Add-Field "Pasta de Dados no Pi 3 (DB + Capas):" $cfg.dataDir 298 126 266

# Mode selector
$lblMode = New-Object System.Windows.Forms.Label
$lblMode.Text = "Modo de Instalacao no Pi 3:"
$lblMode.ForeColor = $cMuted
$lblMode.Font = New-Object System.Drawing.Font("Segoe UI", 8.5, [System.Drawing.FontStyle]::Bold)
$lblMode.Location = New-Object System.Drawing.Point(18, 182)
$lblMode.AutoSize = $true
$form.Controls.Add($lblMode)

$cmbMode = New-Object System.Windows.Forms.ComboBox
$cmbMode.DropDownStyle = "DropDownList"
$cmbMode.Items.AddRange(@("CasaOS / Docker (Recomendado)", "Binario Direto (systemd)"))
$cmbMode.SelectedIndex = if ($cfg.mode -eq "systemd") { 1 } else { 0 }
$cmbMode.Location = New-Object System.Drawing.Point(18, 200)
$cmbMode.Size = New-Object System.Drawing.Size(268, 26)
$cmbMode.BackColor = $cCard
$cmbMode.ForeColor = $cText
$form.Controls.Add($cmbMode)

$btnDetect = New-Object System.Windows.Forms.Button
$btnDetect.Text = "Detectar Arquitetura via SSH"
$btnDetect.Location = New-Object System.Drawing.Point(298, 199)
$btnDetect.Size = New-Object System.Drawing.Size(266, 28)
$btnDetect.FlatStyle = "Flat"
$btnDetect.BackColor = $cCard
$btnDetect.ForeColor = $cText
$btnDetect.FlatAppearance.BorderColor = $cBorder
$form.Controls.Add($btnDetect)

# Main Action Button
$btnDeploy = New-Object System.Windows.Forms.Button
$btnDeploy.Text = "COMPILAR & ATUALIZAR PI 3 AGORA"
$btnDeploy.Font = New-Object System.Drawing.Font("Segoe UI", 10.5, [System.Drawing.FontStyle]::Bold)
$btnDeploy.Location = New-Object System.Drawing.Point(18, 240)
$btnDeploy.Size = New-Object System.Drawing.Size(546, 40)
$btnDeploy.FlatStyle = "Flat"
$btnDeploy.BackColor = $cCyan
$btnDeploy.ForeColor = [System.Drawing.Color]::Black
$btnDeploy.FlatAppearance.BorderSize = 0
$form.Controls.Add($btnDeploy)

# Secondary Quick Links
$btnOpenWeb = New-Object System.Windows.Forms.Button
$btnOpenWeb.Text = "Abrir SENTRYweb (Pi 3)"
$btnOpenWeb.Location = New-Object System.Drawing.Point(18, 288)
$btnOpenWeb.Size = New-Object System.Drawing.Size(176, 30)
$btnOpenWeb.FlatStyle = "Flat"
$btnOpenWeb.BackColor = $cCard
$btnOpenWeb.ForeColor = $cText
$btnOpenWeb.FlatAppearance.BorderColor = $cBorder
$form.Controls.Add($btnOpenWeb)

$btnOpenMgr = New-Object System.Windows.Forms.Button
$btnOpenMgr.Text = "Abrir SENTRYmanager"
$btnOpenMgr.Location = New-Object System.Drawing.Point(203, 288)
$btnOpenMgr.Size = New-Object System.Drawing.Size(176, 30)
$btnOpenMgr.FlatStyle = "Flat"
$btnOpenMgr.BackColor = $cCard
$btnOpenMgr.ForeColor = $cCyan
$btnOpenMgr.FlatAppearance.BorderColor = $cBorder
$form.Controls.Add($btnOpenMgr)

$btnCopyKey = New-Object System.Windows.Forms.Button
$btnCopyKey.Text = "Configurar SSH sem senha"
$btnCopyKey.Location = New-Object System.Drawing.Point(388, 288)
$btnCopyKey.Size = New-Object System.Drawing.Size(176, 30)
$btnCopyKey.FlatStyle = "Flat"
$btnCopyKey.BackColor = $cCard
$btnCopyKey.ForeColor = $cMuted
$btnCopyKey.FlatAppearance.BorderColor = $cBorder
$form.Controls.Add($btnCopyKey)

# Log Box
$txtLog = New-Object System.Windows.Forms.TextBox
$txtLog.Multiline = $true
$txtLog.ReadOnly = $true
$txtLog.ScrollBars = "Vertical"
$txtLog.Location = New-Object System.Drawing.Point(18, 328)
$txtLog.Size = New-Object System.Drawing.Size(546, 175)
$txtLog.BackColor = [System.Drawing.Color]::FromArgb(5, 6, 8)
$txtLog.ForeColor = [System.Drawing.Color]::FromArgb(203, 213, 225)
$txtLog.Font = New-Object System.Drawing.Font("Consolas", 9)
$txtLog.BorderStyle = "FixedSingle"
$form.Controls.Add($txtLog)

function Write-Log($msg) {
    $ts = (Get-Date).ToString("HH:mm:ss")
    $txtLog.AppendText("[$ts] $msg`r`n")
    $txtLog.SelectionStart = $txtLog.Text.Length
    $txtLog.ScrollToCaret()
    [System.Windows.Forms.Application]::DoEvents()
}

function Save-Config {
    $obj = @{
        ip      = $txtIp.Text.Trim()
        user    = $txtUser.Text.Trim()
        arch    = $cmbArch.SelectedItem.ToString()
        mode    = if ($cmbMode.SelectedIndex -eq 1) { "systemd" } else { "docker" }
        libPath = $txtLib.Text.Trim()
        dataDir = $txtData.Text.Trim()
        port    = $txtPort.Text.Trim()
    }
    $obj | ConvertTo-Json | Set-Content -Path $ConfigPath -Encoding UTF8
    return $obj
}

$btnOpenWeb.Add_Click({
    $c = Save-Config
    Start-Process "http://$($c.ip):$($c.port)"
})

$btnOpenMgr.Add_Click({
    $c = Save-Config
    Start-Process "http://$($c.ip):$($c.port)/#/manager"
})

$btnCopyKey.Add_Click({
    $c = Save-Config
    $keyPath = "$env:USERPROFILE\.ssh\id_ed25519"
    if (-not (Test-Path "$keyPath.pub")) {
        Write-Log "Gerando chave SSH ed25519 local..."
        New-Item -ItemType Directory -Force -Path "$env:USERPROFILE\.ssh" | Out-Null
        & ssh-keygen -t ed25519 -N '""' -f $keyPath | Out-Null
    }
    $pub = (Get-Content "$keyPath.pub" -Raw).Trim()
    Write-Log "Abrindo janela SSH para autorizar login sem senha em $($c.user)@$($c.ip)..."
    Write-Log "Digite a senha do usuario '$($c.user)' uma unica vez na janela preta que abriu."
    $psCmd = "`$pub = '$pub'; `$pub | ssh $($c.user)@$($c.ip) 'mkdir -p ~/.ssh && chmod 700 ~/.ssh && cat >> ~/.ssh/authorized_keys && chmod 600 ~/.ssh/authorized_keys && echo CHAVE_INSTALADA_COM_SUCESSO'; Read-Host 'Pressione Enter para fechar'"
    Start-Process powershell -ArgumentList "-NoProfile", "-Command", $psCmd -Wait
    Write-Log "Chave SSH configurada! Agora clique em 'Detectar Arquitetura' e depois em 'COMPILAR & ATUALIZAR'."
})

$btnDetect.Add_Click({
    $c = Save-Config
    Write-Log "Conectando em $($c.user)@$($c.ip) para checar arquitetura, Docker e pastas..."
    try {
        $probe = 'echo ARCH=$(uname -m); (docker --version 2>/dev/null || sudo -n docker --version 2>/dev/null || echo NO_DOCKER); ls -d /DATA/Downloads/* /DATA/Media/* 2>/dev/null || true'
        $lines = ssh -o BatchMode=yes -o ConnectTimeout=6 "$($c.user)@$($c.ip)" $probe 2>&1
        if ($LASTEXITCODE -ne 0) {
            Write-Log "SSH pediu senha ou recusou chave. Clique primeiro em 'Configurar SSH sem senha'."
            return
        }
        foreach ($ln in $lines) {
            $s = "$ln".Trim()
            if (-not $s) { continue }
            Write-Log "Pi 3: $s"
            if ($s -match "ARCH=(aarch64|arm64)") {
                $cmbArch.SelectedItem = "arm64"
                Write-Log "-> Arquitetura selecionada automaticamente: arm64 (64-bit)"
            } elseif ($s -match "ARCH=(armv7|armhf|armv6)") {
                $cmbArch.SelectedItem = "armv7"
                Write-Log "-> Arquitetura selecionada automaticamente: armv7 (32-bit)"
            }
            if ($s -match "(?i)^/DATA/Downloads/mangas$") {
                $txtLib.Text = $s
                Write-Log "-> Pasta de mangas detectada automaticamente: $s"
            }
        }
        Save-Config | Out-Null
    } catch {
        Write-Log "ERRO ao conectar via SSH: $($_.Exception.Message)"
    }
})

$btnDeploy.Add_Click({
    $c = Save-Config
    $btnDeploy.Enabled = $false
    $btnDeploy.Text = "COMPILANDO & ENVIANDO..."
    try {
        # 1. Cross-compile Go binary on Windows (~4s)
        if (Test-Path $LocalGo) {
            $env:GOROOT = Join-Path $Toolchain "go"
            $env:GOPATH = Join-Path $Toolchain "gopath"
            $env:GOCACHE = Join-Path $Toolchain "gocache"
            $env:PATH = "$(Join-Path $Toolchain 'go\bin');$env:PATH"
            $goBin = $LocalGo
        } else {
            $goBin = "go"
        }

        $distDir = Join-Path $Root "dist"
        New-Item -ItemType Directory -Force -Path $distDir | Out-Null
        $outBin = Join-Path $distDir "sentryweb"

        Write-Log "1/3 Compilando binario Linux ($($c.arch)) no Windows..."
        Push-Location $Root
        $env:CGO_ENABLED = "0"
        $env:GOOS = "linux"
        if ($c.arch -eq "armv7") {
            $env:GOARCH = "arm"
            $env:GOARM = "7"
        } else {
            $env:GOARCH = "arm64"
            Remove-Item Env:GOARM -ErrorAction SilentlyContinue
        }
        & $goBin build -trimpath -ldflags="-s -w" -o $outBin .
        $buildExit = $LASTEXITCODE
        Pop-Location
        if ($buildExit -ne 0) { throw "Falha na compilacao Go (exit $buildExit)" }

        $sizeMB = [math]::Round((Get-Item $outBin).Length / 1MB, 2)
        Write-Log "Binario pronto ($sizeMB MB)!"

        $target = "$($c.user)@$($c.ip)"

        if ($c.mode -eq "docker") {
            Write-Log "2/3 Enviando binario + Dockerfile.prebuilt para $target..."
            # Generate compose aligned with user's configured paths
            $composeTmp = Join-Path $distDir "docker-compose.deploy.yml"
            $composeContent = (Get-Content (Join-Path $Root "docker-compose.yml") -Raw) `
                -replace "build: \.", "build:`n      context: .`n      dockerfile: Dockerfile.prebuilt" `
                -replace "/DATA/Media/Mangas", $c.libPath `
                -replace "/DATA/AppData/sentryweb", $c.dataDir `
                -replace 'published: "8080"', "published: `"$($c.port)`"" `
                -replace "http://192\.168\.0\.100:8080/icon-512\.png", "http://$($c.ip):$($c.port)/icon-512.png"
            Set-Content -Path $composeTmp -Value $composeContent -Encoding UTF8

            $deployCmd = "mkdir -p ~/sentryweb-deploy && (mkdir -p '$($c.dataDir)' 2>/dev/null || sudo mkdir -p '$($c.dataDir)') && (sudo mkdir -p /mnt /media 2>/dev/null || true)"
            ssh $target $deployCmd
            scp $outBin (Join-Path $Root "Dockerfile.prebuilt") "${target}:~/sentryweb-deploy/"
            scp $composeTmp "${target}:~/sentryweb-deploy/docker-compose.yml"

            Write-Log "3/3 Atualizando imagem e container no Pi 3 (CasaOS/Docker)..."
            $remoteRun = 'cd ~/sentryweb-deploy && DK=docker; docker ps >/dev/null 2>&1 || DK="sudo docker"; $DK build -f Dockerfile.prebuilt -t sentryweb:latest . && ($DK compose up -d --force-recreate || docker-compose up -d --force-recreate)'
            $out = ssh $target $remoteRun 2>&1
            foreach ($line in $out) { Write-Log "$line" }
            if ($LASTEXITCODE -eq 0) {
                Write-Log "SUCESSO! SENTRYweb rodando em http://$($c.ip):$($c.port)"
            } else {
                Write-Log "ATENCAO: comando retornou codigo $LASTEXITCODE. Verifique o log acima."
            }
        } else {
            Write-Log "2/3 Enviando binario para $target (systemd)..."
            scp $outBin "${target}:/tmp/sentryweb.new"
            scp (Join-Path $Root "scripts\sentryweb.service") "${target}:/tmp/sentryweb.service"
            Write-Log "3/3 Instalando e reiniciando servico systemd..."
            $remoteRun = "sudo mkdir -p /opt/sentryweb/data && sudo mv /tmp/sentryweb.new /opt/sentryweb/sentryweb && sudo chmod +x /opt/sentryweb/sentryweb && sudo cp /tmp/sentryweb.service /etc/systemd/system/sentryweb.service && sudo systemctl daemon-reload && sudo systemctl enable --now sentryweb && sudo systemctl restart sentryweb"
            $out = ssh $target $remoteRun 2>&1
            foreach ($line in $out) { Write-Log "$line" }
            Write-Log "SUCESSO! Servico systemd atualizado em http://$($c.ip):$($c.port)"
        }
    } catch {
        Write-Log "ERRO: $($_.Exception.Message)"
        [System.Windows.Forms.MessageBox]::Show($_.Exception.Message, "Erro no Deploy", "OK", "Error") | Out-Null
    } finally {
        $btnDeploy.Enabled = $true
        $btnDeploy.Text = "COMPILAR & ATUALIZAR PI 3 AGORA"
    }
})

Write-Log "Pronto! Configure o IP do seu Pi 3 acima e clique em COMPILAR & ATUALIZAR."
Write-Log "Dica: clique em 'Configurar SSH sem senha' uma unica vez para atualizacoes em 1 clique."

[void]$form.ShowDialog()
