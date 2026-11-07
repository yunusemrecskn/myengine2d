<#
    MyEngine 2D — Windows başlatıcı ve paketleyici

    Çift tıklama için kök klasördeki .bat dosyaları bu betiği çağırır:
        MyEngine.bat          → editörü derler ve açar (Debug)
        Paketle-Windows.bat   → Release derler; dist\ altına kurulum programı
                                (MyEngine2D-<sürüm>-Windows-x64-Setup.exe) ve
                                taşınabilir zip üretir

    Komut isteminden:
        powershell -ExecutionPolicy Bypass -File tools\windows\MyEngine.ps1 -Mode run
        powershell -ExecutionPolicy Bypass -File tools\windows\MyEngine.ps1 -Mode package
        powershell -ExecutionPolicy Bypass -File tools\windows\MyEngine.ps1 -Mode test

    Gerekenler: Visual Studio 2022 (veya 2019/2026) "Desktop development with C++"
    ya da yalnız Build Tools. Yoksa betik winget ile kurmayı önerir.

    İlk çalıştırmada bağımlılıklar (SDL2, GLEW, GLM, Box2D) sabit sürümlü vcpkg
    ile %LOCALAPPDATA%\MyEngine\vcpkg altına kurulur; bu birkaç dakika sürer.
    Sonraki açılışlar yalnız değişen dosyaları derler.

    MYENGINE_SCCACHE ortam değişkeni sccache.exe'nin yolunu verirse (CI) derleme
    Ninja ile ve derleme önbelleğiyle yapılır: değişmeyen dosyalar yeniden
    derlenmez. Klasör build\windows-ninja.
#>
[CmdletBinding()]
param(
    [ValidateSet('run', 'package', 'test')]
    [string]$Mode = 'run',

    [ValidateSet('', 'Debug', 'Release')]
    [string]$Config = '',

    # Pencere sonunda Enter beklemez ve soru sormaz (CI, otomasyon).
    [switch]$NoPause,

    # CI testi kaynak/binary kimliğiyle tools/qa.py üzerinden bir kez yürütür.
    # Yalnız test modunda: test hedeflerini derle, CTest'i sonraki aşamaya bırak.
    [switch]$DeferTests
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'   # Invoke-WebRequest ilerleme çubuğu çok yavaşlatır
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

# Bağımlılık sürümleri her makinede aynı olsun diye vcpkg bir sürüm etiketine
# sabitlenir (SDL2 2.32, GLEW 2.3.1, GLM 1.0.3, Box2D 3.1.1).
$VcpkgTag   = '2026.07.29'
$ProjectDir = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$BuildDir   = Join-Path $ProjectDir 'build\windows'
$DistDir    = Join-Path $ProjectDir 'dist'
$PackageName = 'MyEngine2D'

if (-not $Config) {
    $Config = if ($Mode -eq 'package') { 'Release' } else { 'Debug' }
}
if ($env:MYENGINE_CONFIG) { $Config = $env:MYENGINE_CONFIG }

# ── Yardımcılar ────────────────────────────────────────────────────────────
function Write-Step([string]$Text) {
    Write-Host ''
    Write-Host "==> $Text" -ForegroundColor Cyan
}

function Wait-ForUser {
    if (-not $NoPause) {
        Write-Host ''
        [void](Read-Host "Bu pencereyi kapatmak için Enter'a basın")
    }
}

function Stop-WithError([string]$Message) {
    Write-Host ''
    Write-Host "MyEngine: $Message" -ForegroundColor Red
    Wait-ForUser
    exit 1
}

function Invoke-Native([string]$File, [string[]]$Arguments, [string]$What) {
    & $File @Arguments
    if ($LASTEXITCODE -ne 0) {
        Stop-WithError "$What başarısız oldu (çıkış kodu $LASTEXITCODE). Ayrıntı yukarıdaki çıktıda."
    }
}

# Pencereli (GUI) uygulamanın komut satırı modunu çalıştırır: PowerShell GUI
# uygulamalarını beklemez, bu yüzden Start-Process -Wait ve dosyaya yönlendirme.
function Invoke-Cli([string]$File, [string[]]$Arguments, [string]$What) {
    $out = [System.IO.Path]::GetTempFileName()
    $err = [System.IO.Path]::GetTempFileName()
    $quoted = ($Arguments | ForEach-Object { '"' + $_ + '"' }) -join ' '
    $proc = Start-Process -FilePath $File -ArgumentList $quoted -Wait -NoNewWindow -PassThru `
        -RedirectStandardOutput $out -RedirectStandardError $err
    Get-Content -Path $out -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 15
    if ($proc.ExitCode -ne 0) {
        Get-Content -Path $err -Encoding UTF8 -ErrorAction SilentlyContinue | Select-Object -Last 30
        Stop-WithError "$What başarısız oldu (çıkış kodu $($proc.ExitCode))."
    }
    Remove-Item -Force $out, $err -ErrorAction SilentlyContinue
}

# python / python3 / py -3 (dizi: komut + ön argümanlar).
# Inno Setup derleyicisi (kurulum programı için). Yoksa $null.
function Find-InnoSetup {
    $onPath = Get-Command iscc -ErrorAction SilentlyContinue
    if ($onPath) { return $onPath.Source }
    foreach ($base in @(${env:ProgramFiles(x86)}, $env:ProgramFiles, (Join-Path $env:LOCALAPPDATA 'Programs'))) {
        if (-not $base) { continue }
        foreach ($dir in @('Inno Setup 6', 'Inno Setup 7')) {
            $candidate = Join-Path $base "$dir\ISCC.exe"
            if (Test-Path $candidate) { return $candidate }
        }
    }
    return $null
}

function Find-Python {
    foreach ($name in @('python', 'python3')) {
        $cmd = Get-Command $name -ErrorAction SilentlyContinue
        if ($cmd -and $cmd.Source -notlike '*WindowsApps*') { return ,@($cmd.Source) }
    }
    $py = Get-Command py -ErrorAction SilentlyContinue
    if ($py) { return ,@($py.Source, '-3') }
    return $null
}

function Find-VisualStudio {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path $vswhere)) { return $null }
    # C++ araçları kurulu en yeni Visual Studio / Build Tools.
    $query = { param($Name)
        $value = & $vswhere -latest -products * `
            -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property $Name
        if ($LASTEXITCODE -ne 0 -or -not $value) { return '' }
        return (@($value)[0]).Trim()
    }
    $path = & $query 'installationPath'
    if (-not $path) { return $null }
    return [pscustomobject]@{
        installationPath    = $path
        installationVersion = & $query 'installationVersion'
        displayName         = & $query 'displayName'
    }
}

function Get-Generator($vs) {
    switch ([int]($vs.installationVersion.Split('.')[0])) {
        16 { return 'Visual Studio 16 2019' }
        17 { return 'Visual Studio 17 2022' }
        18 { return 'Visual Studio 18 2026' }
        default { return $null }   # CMake bildiği en yeni sürümü seçer
    }
}

function Find-CMake($vs) {
    # Visual Studio'nun kendi CMake'i, o sürümün üretecini her zaman tanır.
    $bundled = Join-Path $vs.installationPath `
        'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    if (Test-Path $bundled) { return $bundled }
    $onPath = Get-Command cmake -ErrorAction SilentlyContinue
    if ($onPath) { return $onPath.Source }
    return $null
}

# vcvars64 ortamını bu sürece alır (Ninja üreteci cl.exe'yi PATH'te bekler).
function Import-VsEnvironment($vs) {
    $vcvars = Join-Path $vs.installationPath 'VC\Auxiliary\Build\vcvars64.bat'
    if (-not (Test-Path $vcvars)) { Stop-WithError "vcvars64.bat bulunamadı: $vcvars" }
    $bat = Join-Path $env:TEMP 'myengine_vcvars_env.bat'
    Set-Content -Path $bat -Encoding ASCII -Value "@call `"$vcvars`" >nul 2>&1`r`n@set"
    $lines = & $env:ComSpec /d /c $bat
    Remove-Item -Force $bat -ErrorAction SilentlyContinue
    foreach ($line in $lines) {
        $i = $line.IndexOf('=')
        if ($i -gt 0) {
            [Environment]::SetEnvironmentVariable($line.Substring(0, $i), $line.Substring($i + 1), 'Process')
        }
    }
    if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
        Stop-WithError 'Visual Studio ortamı alınamadı (cl.exe PATH''te yok).'
    }
}

function Find-Ninja($vs) {
    $bundled = Join-Path $vs.installationPath 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
    if (Test-Path $bundled) { return $bundled }
    $onPath = Get-Command ninja -ErrorAction SilentlyContinue
    if ($onPath) { return $onPath.Source }
    return $null
}

# ── 1) Visual Studio C++ araçları ──────────────────────────────────────────
Set-Location $ProjectDir
Write-Host "MyEngine 2D — $Mode ($Config)" -ForegroundColor White

Write-Step 'Visual Studio C++ araçları aranıyor'
$vs = Find-VisualStudio
if (-not $vs) {
    Write-Host 'Visual Studio C++ derleme araçları bulunamadı.' -ForegroundColor Yellow
    Write-Host 'Gerekli olan: Visual Studio 2022 Community (ücretsiz) içinde'
    Write-Host '"Desktop development with C++" iş yükü ya da yalnız Build Tools.'
    $winget = Get-Command winget -ErrorAction SilentlyContinue
    if ($winget -and -not $NoPause) {
        $answer = Read-Host 'Visual Studio Build Tools 2022 şimdi kurulsun mu? (E/H)'
        if ($answer -match '^[EeYy]') {
            & winget install --id Microsoft.VisualStudio.2022.BuildTools -e `
                --accept-package-agreements --accept-source-agreements `
                --override '--passive --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended'
            $vs = Find-VisualStudio
        }
    }
    if (-not $vs) {
        Stop-WithError ('Visual Studio C++ araçları yok. Kurduktan sonra bu dosyayı yeniden çalıştırın: ' +
                        'https://visualstudio.microsoft.com/downloads/')
    }
}
Write-Host "Bulundu: $($vs.displayName) ($($vs.installationVersion))"

$cmake = Find-CMake $vs
if (-not $cmake) {
    Stop-WithError ('CMake bulunamadı. Visual Studio Installer''da "C++ CMake tools for Windows" ' +
                    'bileşenini ekleyin ya da https://cmake.org adresinden CMake kurun.')
}
$generator = Get-Generator $vs
$compilerCache = $env:MYENGINE_SCCACHE
$ninja = $null
if ($compilerCache) {
    # sccache-action yolu uzantısız ve '/' ile verir (…\x64/sccache).
    $compilerCache = $compilerCache.Replace('/', '\')
    if (-not (Test-Path $compilerCache -PathType Leaf) -and (Test-Path "$compilerCache.exe" -PathType Leaf)) {
        $compilerCache = "$compilerCache.exe"
    }
    if (-not (Test-Path $compilerCache -PathType Leaf)) { Stop-WithError "MYENGINE_SCCACHE bulunamadı: $compilerCache" }
    $ninja = Find-Ninja $vs
    if (-not $ninja) { Stop-WithError 'Ninja bulunamadı (Visual Studio "C++ CMake tools" bileşeni).' }
    Import-VsEnvironment $vs
    # Ninja Multi-Config, Visual Studio gibi <klasör>\<Config>\ altına yazar.
    $generator = 'Ninja Multi-Config'
    $BuildDir = Join-Path $ProjectDir 'build\windows-ninja'
    Write-Host "Derleme önbelleği: $compilerCache (Ninja)"
}

# ── 2) vcpkg (bağımlılık yöneticisi) ───────────────────────────────────────
Write-Step 'Bağımlılık yöneticisi (vcpkg) hazırlanıyor'
$ownVcpkg = -not $env:MYENGINE_VCPKG_ROOT
$VcpkgRoot = if ($ownVcpkg) { Join-Path $env:LOCALAPPDATA 'MyEngine\vcpkg' } else { $env:MYENGINE_VCPKG_ROOT }
$marker = Join-Path $VcpkgRoot '.myengine-vcpkg-tag'
$toolchain = Join-Path $VcpkgRoot 'scripts\buildsystems\vcpkg.cmake'

# Betiğin kendi kurduğu vcpkg başka bir sürümdeyse yenilenir.
if ($ownVcpkg -and (Test-Path $VcpkgRoot)) {
    $installedTag = if (Test-Path $marker) { (Get-Content $marker -Raw).Trim() } else { '' }
    if ($installedTag -ne $VcpkgTag) {
        Write-Host "vcpkg $VcpkgTag sürümüne güncelleniyor..."
        Remove-Item -Recurse -Force $VcpkgRoot
    }
}

if (-not (Test-Path $toolchain)) {
    if (-not $ownVcpkg) { Stop-WithError "MYENGINE_VCPKG_ROOT geçerli bir vcpkg klasörü değil: $VcpkgRoot" }
    New-Item -ItemType Directory -Force -Path (Split-Path $VcpkgRoot) | Out-Null
    $git = Get-Command git -ErrorAction SilentlyContinue
    if ($git) {
        Write-Host "vcpkg $VcpkgTag indiriliyor (git)..."
        # Yalnız etiketin kendisi (geçmişsiz); clone --branch <etiket> gereksiz
        # "is not a commit" ve "detached HEAD" iletileri yazar.
        Invoke-Native $git.Source @('init', '-q', $VcpkgRoot) 'vcpkg indirme'
        Invoke-Native $git.Source @('-C', $VcpkgRoot, 'fetch', '-q', '--depth', '1',
            'https://github.com/microsoft/vcpkg.git', "refs/tags/${VcpkgTag}:refs/tags/${VcpkgTag}") 'vcpkg indirme'
        Invoke-Native $git.Source @('-C', $VcpkgRoot, '-c', 'advice.detachedHead=false',
            'checkout', '-q', "tags/$VcpkgTag") 'vcpkg indirme'
    } else {
        Write-Host "vcpkg $VcpkgTag indiriliyor (zip)..."
        $zip = Join-Path $env:TEMP "vcpkg-$VcpkgTag.zip"
        $unpack = Join-Path $env:TEMP "vcpkg-$VcpkgTag"
        Invoke-WebRequest -UseBasicParsing -OutFile $zip `
            -Uri "https://github.com/microsoft/vcpkg/archive/refs/tags/$VcpkgTag.zip"
        if (Test-Path $unpack) { Remove-Item -Recurse -Force $unpack }
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        [System.IO.Compression.ZipFile]::ExtractToDirectory($zip, $unpack)
        Move-Item (Join-Path $unpack "vcpkg-$VcpkgTag") $VcpkgRoot
        Remove-Item -Recurse -Force $unpack, $zip
    }
    Set-Content -Path $marker -Value $VcpkgTag -Encoding ASCII
}

if (-not (Test-Path (Join-Path $VcpkgRoot 'vcpkg.exe'))) {
    Invoke-Native (Join-Path $VcpkgRoot 'bootstrap-vcpkg.bat') @('-disableMetrics') 'vcpkg kurulumu'
}
$env:VCPKG_ROOT = $VcpkgRoot
$env:VCPKG_DISABLE_METRICS = '1'
$env:PYTHONIOENCODING = 'utf-8'   # script SDK aracının Türkçe çıktısı

# ── 3) CMake yapılandırma ──────────────────────────────────────────────────
Write-Step 'Proje yapılandırılıyor (ilk seferde bağımlılıklar derlenir, birkaç dakika sürebilir)'
$cache = Join-Path $BuildDir 'CMakeCache.txt'
if ($generator -and (Test-Path $cache)) {
    # Visual Studio sürümü değiştiyse eski yapılandırma yeni üreteçle çakışır.
    $line = Select-String -Path $cache -Pattern '^CMAKE_GENERATOR:INTERNAL=(.*)$' | Select-Object -First 1
    if ($line -and $line.Matches[0].Groups[1].Value -ne $generator) {
        Write-Host 'Visual Studio sürümü değişmiş; eski yapılandırma siliniyor.'
        Remove-Item -Force $cache
        Remove-Item -Recurse -Force (Join-Path $BuildDir 'CMakeFiles') -ErrorAction SilentlyContinue
    }
}

$withTests = if ($Mode -eq 'test') { 'ON' } else { 'OFF' }
# --no-warn-unused-cli: var olan derleme klasörü yeniden yapılandırılırken
# CMAKE_TOOLCHAIN_FILE kullanılmaz; CMake bunun için uyarı yazmasın.
$configureArgs = @(
    '--no-warn-unused-cli',
    '-S', $ProjectDir, '-B', $BuildDir,
    "-DCMAKE_TOOLCHAIN_FILE=$toolchain",
    '-DVCPKG_TARGET_TRIPLET=x64-windows',
    '-DMYENGINE_BUILD_EDITOR=ON',
    "-DBUILD_TESTING=$withTests",
    "-DMYENGINE_BUILD_BENCH=$withTests"
)
# OpenGL ve Vulkan birlikte derlenir: Vulkan başlıkları ve yükleyicisi
# (vulkan-1.dll) vcpkg'den gelir, SDK gerekmez. Oyuncu Ayarlar > Görüntü'den
# seçer; sürücüsü Vulkan'ı açamazsa oyun OpenGL'e geçer.
# MYENGINE_NO_VULKAN=1 Vulkan'sız derler.
if ($env:MYENGINE_NO_VULKAN -eq '1') { $configureArgs += '-DMYENGINE_ENABLE_VULKAN=OFF' }
if ($compilerCache) {
    # Hata ayıklama bilgisi nesnenin içinde (/Z7): ortak .pdb'ye yazan /Zi
    # önbelleğe alınamaz.
    $configureArgs += @(
        "-DCMAKE_MAKE_PROGRAM=$($ninja.Replace('\', '/'))",
        "-DCMAKE_C_COMPILER_LAUNCHER=$($compilerCache.Replace('\', '/'))",
        "-DCMAKE_CXX_COMPILER_LAUNCHER=$($compilerCache.Replace('\', '/'))",
        '-DCMAKE_POLICY_DEFAULT_CMP0141=NEW',
        '-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>'
    )
} else {
    $configureArgs += @('-A', 'x64')
}
if ($generator) { $configureArgs = @('-G', $generator) + $configureArgs }
Invoke-Native $cmake $configureArgs 'CMake yapılandırması'

# ── 4) Derleme ─────────────────────────────────────────────────────────────
Write-Step "Derleniyor ($Config)"
$buildArgs = @('--build', $BuildDir, '--config', $Config, '--parallel')
if ($Mode -ne 'test') { $buildArgs += @('--target', 'MyEngine') }
Invoke-Native $cmake $buildArgs 'Derleme'

$exe = Join-Path $BuildDir "$Config\MyEngine.exe"
if (-not (Test-Path $exe)) { Stop-WithError "Derlenen uygulama bulunamadı: $exe" }

switch ($Mode) {
    'run' {
        # Editör bu pencereden BAĞIMSIZ, gizli bir komut işlemcisi altında
        # başlar; günlükler dosyaya yazılır. Bu pencereyi kapatmak editörü
        # kapatmaz.
        Write-Step 'Editör açılıyor'
        $log = Join-Path $BuildDir 'MyEngine.log'
        Set-Content -Path $log -Value $null
        $cmdLine = '/d /c ""{0}" > "{1}" 2>&1"' -f $exe, $log
        $proc = Start-Process -FilePath $env:ComSpec -ArgumentList $cmdLine `
            -WorkingDirectory $ProjectDir -WindowStyle Hidden -PassThru
        Start-Sleep -Seconds 3
        if ($proc.HasExited) {
            Write-Host ''
            Write-Host 'MyEngine açılır açılmaz kapandı. Günlüğün son satırları:' -ForegroundColor Red
            Get-Content -Path $log -Encoding UTF8 -Tail 25 -ErrorAction SilentlyContinue
            Stop-WithError 'Editör başlatılamadı.'
        }
        Write-Host ''
        Write-Host 'MyEngine 2D açıldı (bu pencereden bağımsız çalışıyor).' -ForegroundColor Green
        Write-Host "Günlük: $log"
        Write-Host 'Bu pencereyi kapatabilirsiniz; editör açık kalır.'
        if (-not $NoPause) { Start-Sleep -Seconds 4 }
    }

    'package' {
        Write-Step 'Paket hazırlanıyor'
        $stage = Join-Path $DistDir $PackageName
        if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
        Invoke-Native $cmake @('--install', $BuildDir, '--config', $Config, '--prefix', $stage) 'Paket kurulumu'
        # Visual C++ çalışma zamanı da aranır: derleme makinesinde sistemde kurulu
        # olduğundan eksikliği orada fark edilmez, kullanıcının bilgisayarında açılmaz.
        foreach ($required in @('MyEngine.exe', 'MyEngineCore.dll', 'SDL2.dll',
                                'vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll',
                                'engine\player\MyEnginePlayer.exe', 'engine\player\MyEngineCore.dll',
                                'engine\player\vcruntime140.dll', 'engine\player\msvcp140.dll',
                                'engine\templates', 'engine\Assets\fonts\Inter.ttf')) {
            if (-not (Test-Path (Join-Path $stage $required))) {
                Stop-WithError "Pakette $required eksik; kurulum kurallarını kontrol edin."
            }
        }
        # Vulkan'lı derleme: yükleyici (vulkan-1.dll) exe'nin yanında olmalı,
        # yoksa Vulkan sürücüsü olmayan bilgisayarda oyun hiç açılmaz.
        $vulkanOn = Select-String -Path (Join-Path $BuildDir 'CMakeCache.txt') `
            -Pattern '^MYENGINE_ENABLE_VULKAN:BOOL=ON' -Quiet
        if ($vulkanOn) {
            foreach ($required in @('vulkan-1.dll', 'engine\player\vulkan-1.dll')) {
                if (-not (Test-Path (Join-Path $stage $required))) {
                    Stop-WithError "Pakette $required eksik (Vulkan yükleyicisi)."
                }
            }
            Write-Host '   çizim arka uçları: OpenGL, Vulkan'
        } else {
            Write-Host '   çizim arka uçları: OpenGL' -ForegroundColor Yellow
        }

        # Kullanıcıların kendi C++ script'leri için başlıklar ve .lib'ler.
        Write-Step 'Script SDK (başlıklar ve kütüphaneler)'
        $python = Find-Python
        if (-not $python) { Stop-WithError 'Python bulunamadı (script SDK aracı için gerekli).' }
        $sdkSource = Join-Path $BuildDir "$Config\script_sdk.txt"
        $pyArgs = @()
        if ($python.Count -gt 1) { $pyArgs += $python[1..($python.Count - 1)] }
        $pyArgs += @((Join-Path $ProjectDir 'tools\make_script_sdk.py'),
            '--sdk', $sdkSource, '--out', (Join-Path $stage 'engine\sdk'))
        Invoke-Native $python[0] $pyArgs 'Script SDK'

        # Script'li her şablon hazır derlenmiş script'lerle gelir: Build Tools'u olmayan
        # kullanıcı da örneği açıp oynayabilir ve dışa aktarabilir. Şablonlar adla
        # değil yapıyla bulunur (Scripts\ klasörü olanlar).
        $engineExe = Join-Path $stage 'MyEngine.exe'
        $scriptedTemplates = @(Get-ChildItem -Directory (Join-Path $stage 'engine\templates') |
            Where-Object { Test-Path (Join-Path $_.FullName 'Scripts') } | ForEach-Object { $_.FullName })
        foreach ($tpl in $scriptedTemplates) {
            Write-Step "Şablonun hazır script modülü: $(Split-Path $tpl -Leaf)"
            Invoke-Cli $engineExe @('--build-scripts', $tpl, '--release', '--out',
                (Join-Path $tpl '.myengine\build\debug\GameScripts.dll')) 'Script derleme'
            Remove-Item -Recurse -Force (Join-Path $tpl '.myengine\build\release') -ErrorAction SilentlyContinue
        }

        $work = Join-Path $env:TEMP 'myengine_package_smoke'
        foreach ($tpl in $scriptedTemplates) {
            Write-Step "Doğrulama: $(Split-Path $tpl -Leaf) şablonu dışa aktarılıyor"
            if (Test-Path $work) { Remove-Item -Recurse -Force $work }
            New-Item -ItemType Directory -Path $work | Out-Null
            Copy-Item -Recurse $tpl (Join-Path $work 'Proje')
            Remove-Item -Force (Join-Path $work 'Proje\template.json') -ErrorAction SilentlyContinue
            Invoke-Cli $engineExe @('--export', (Join-Path $work 'Proje'), '--out', (Join-Path $work 'Cikti'),
                '--name', 'Deneme') 'Dışa aktarma'
            $exported = @('Deneme\Deneme.exe', 'Deneme\GameScripts.dll', 'Deneme\MyEngineCore.dll',
                          'Deneme\SDL2.dll', 'Deneme-Windows.zip')
            if ($vulkanOn) { $exported += 'Deneme\vulkan-1.dll' }
            foreach ($required in $exported) {
                if (-not (Test-Path (Join-Path $work "Cikti\$required"))) {
                    Stop-WithError "Dışa aktarılan oyunda $required eksik."
                }
            }
            Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
        }
        Write-Host "   $($scriptedTemplates.Count) şablon dışa aktarıldı (oyun, script modülü, DLL'ler, zip)"

        # İsteğe bağlı Authenticode imzası (sertifika varsa): exe/dll'ler ve
        # kurulum programı. Yoksa Windows SmartScreen ilk açılışta uyarır.
        $signArgs = $null
        if ($env:MYENGINE_SIGN_PFX) {
            $signtool = Get-ChildItem -Path (Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin') `
                -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
                Where-Object { $_.FullName -like '*\x64\*' } | Sort-Object FullName | Select-Object -Last 1
            if (-not $signtool) { Stop-WithError 'signtool.exe bulunamadı (Windows SDK).' }
            $signArgs = @('sign', '/fd', 'SHA256', '/tr', 'http://timestamp.digicert.com', '/td', 'SHA256',
                          '/f', $env:MYENGINE_SIGN_PFX)
            if ($env:MYENGINE_SIGN_PASSWORD) { $signArgs += @('/p', $env:MYENGINE_SIGN_PASSWORD) }
            Write-Step 'İmzalanıyor'
            $binaries = Get-ChildItem -Path $stage -Recurse -Include *.exe, *.dll |
                Where-Object { $_.Name -notmatch '^(msvcp|vcruntime|concrt)' } | ForEach-Object { $_.FullName }
            Invoke-Native $signtool.FullName ($signArgs + $binaries) 'İmzalama'
        }

        $version = (Select-String -Path (Join-Path $ProjectDir 'CMakeLists.txt') `
            -Pattern 'project\(MyEngine2D VERSION ([0-9.]+)').Matches[0].Groups[1].Value

        # Taşınabilir zip (kurulumsuz kullanım): içinde tek bir MyEngine2D klasörü.
        $zip = Join-Path $DistDir "$PackageName-$version-Windows-x64.zip"
        Get-ChildItem -Path $DistDir -Filter "$PackageName-*Windows-x64.zip" -ErrorAction SilentlyContinue |
            Remove-Item -Force
        # Girdiler tek tek, '/' ayırıcıyla yazılır: Windows PowerShell 5.1'in
        # CreateFromDirectory'si '\' yazar, zip başka sistemlerde bozuk açılır.
        Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
        $archive = [System.IO.Compression.ZipFile]::Open($zip, [System.IO.Compression.ZipArchiveMode]::Create)
        try {
            $base = (Split-Path $stage -Parent).TrimEnd('\').Length + 1
            Get-ChildItem -LiteralPath $stage -Recurse -File -Force | ForEach-Object {
                $entry = $_.FullName.Substring($base).Replace('\', '/')
                [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                    $archive, $_.FullName, $entry, [System.IO.Compression.CompressionLevel]::Optimal)
            }
        } finally {
            $archive.Dispose()
        }

        # Kurulum programı (Başlat menüsü, masaüstü kısayolu, kaldırma, güncelleme).
        Write-Step 'Kurulum programı'
        $setup = Join-Path $DistDir "$PackageName-$version-Windows-x64-Setup.exe"
        Get-ChildItem -Path $DistDir -Filter "$PackageName-*-Setup.exe" -ErrorAction SilentlyContinue |
            Remove-Item -Force
        $iscc = Find-InnoSetup
        if (-not $iscc -and -not $NoPause) {
            $winget = Get-Command winget -ErrorAction SilentlyContinue
            if ($winget) {
                $answer = Read-Host 'Kurulum programı için Inno Setup gerekiyor. Şimdi kurulsun mu? (E/H)'
                if ($answer -match '^[EeYy]') {
                    & winget install --id JRSoftware.InnoSetup -e --accept-package-agreements --accept-source-agreements
                    $iscc = Find-InnoSetup
                }
            }
        }
        if ($iscc) {
            $isccArgs = @('/Q', "/DAppVersion=$version", "/DSourceDir=$stage", "/DOutputDir=$DistDir")
            if ($signArgs) {
                $quotedSign = ($signArgs | ForEach-Object { if ($_ -match '\s') { '$q' + $_ + '$q' } else { $_ } }) -join ' '
                # $q: tırnak, $f: imzalanacak dosya (Inno Setup imza aracı sözdizimi).
                $isccArgs += @("/Smysign=`$q$($signtool.FullName)`$q $quotedSign `$f", '/DSignTool=mysign')
            }
            $isccArgs += (Join-Path $PSScriptRoot 'MyEngine2D.iss')
            Invoke-Native $iscc $isccArgs 'Kurulum programı'
            if (-not (Test-Path $setup)) { Stop-WithError "Kurulum programı üretilemedi: $setup" }
        } else {
            Write-Host 'Inno Setup bulunamadı; kurulum programı atlandı (yalnız zip üretildi).' -ForegroundColor Yellow
            Write-Host 'Kurmak için: winget install JRSoftware.InnoSetup'
        }

        Write-Host ''
        foreach ($file in @($setup, $zip)) {
            if (Test-Path $file) {
                $sizeMb = [math]::Round((Get-Item $file).Length / 1MB, 1)
                Write-Host "Hazır: $file ($sizeMb MB)" -ForegroundColor Green
            }
        }
        Write-Host 'Setup.exe: kurulum programı (önerilen). Zip: kurulumsuz, klasörden çalışır.'
        $shown = if (Test-Path $setup) { $setup } else { $zip }
        if (-not $NoPause) { Start-Process explorer.exe -ArgumentList "/select,`"$shown`"" }
        Wait-ForUser
    }

    'test' {
        if ($DeferTests) {
            Write-Host 'Test hedefleri derlendi; CTest QA aşamasında çalıştırılacak.'
            Wait-ForUser
            break
        }
        Write-Step 'Testler çalıştırılıyor'
        $ctest = Join-Path (Split-Path $cmake) 'ctest.exe'
        Invoke-Native $ctest @('--test-dir', $BuildDir, '-C', $Config, '--output-on-failure') 'Testler'
        Write-Host ''
        Write-Host 'Bütün testler geçti.' -ForegroundColor Green
        Wait-ForUser
    }
}
