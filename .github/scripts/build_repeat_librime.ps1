param(
  [Parameter(Mandatory)][ValidateSet('x86', 'x64')][string] $Arch,
  [Parameter(Mandatory)][string] $BuildRoot,
  [switch] $ReuseArtifacts,
  [switch] $Enhanced,
  [switch] $ReuseVerifiedDownloads
)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
New-Item -ItemType Directory -Path $BuildRoot -Force | Out-Null
$buildDir = (Resolve-Path $BuildRoot).Path
if ($Enhanced -and $Arch -ne 'x64') { throw 'Enhanced Rime is native AMD64 only' }
$source = Join-Path $buildDir 'source'
$out = Join-Path $buildDir 'payload'

$testInputs = Join-Path $buildDir 'test-inputs'
$policyHeaderDir = Join-Path $testInputs 'rime\algo'

if (-not $ReuseArtifacts) {
  function Get-VerifiedArchive($Uri, $Path, $Sha256) {
    if (-not ($ReuseVerifiedDownloads -and (Test-Path -LiteralPath $Path))) {
      Invoke-WebRequest -Uri $Uri -OutFile $Path
    }
    if ((Get-FileHash $Path -Algorithm SHA256).Hash -ine $Sha256) {
      throw "Checksum mismatch: $Uri"
    }
  }

  # Match the official 1.18.0 Windows distribution. C++ plugin ABI changes only
  # within this coherent build; never link the patched core to prebuilt plugins.
  $core = '1c0a468e7fff2b2763400abe1e892ed66d08b00e'
  function Checkout-Commit($Remote, $Sha, $Directory) {
    git init -q $Directory
    # Match the Windows CI checkout for the core and plugins. The pinned
    # long-pinyin patches contain CRLF context. Only set the build repo.
    git -C $Directory config --local core.autocrlf true
    git -C $Directory fetch -q --depth 1 $Remote $Sha
    git -C $Directory checkout -q --detach FETCH_HEAD
    if ((git -C $Directory rev-parse HEAD) -ne $Sha) { throw "Unexpected commit: $Remote" }
  }
  Checkout-Commit 'https://github.com/rime/librime.git' $core $source
  git -C $source submodule update --init --depth 1 deps/spdlog

  $patch = Join-Path $repo 'patches\librime-1.18.0-repeat-learning.patch'
  git -C $source apply --check $patch
  git -C $source apply $patch
  if ($Enhanced) {
    foreach ($name in @(
      'librime-1.18.0-long-pinyin.patch',
      'long-pinyin-v2-with-retention.patch',
      'librime-1.18.0-short-repeat.patch',
      'librime-1.18.0-short-fallback.patch',
      'librime-1.18.0-short-alternatives.patch',
      'librime-1.18.0-paired-correction.patch'
    )) {
      $enginePatch = Join-Path $repo "patches\$name"
      git -C $source apply --check $enginePatch
      git -C $source apply $enginePatch
    }
  }

  $plugins = @(
    @{ name = 'lua'; repository = 'hchunhui/librime-lua'; commit = '6da5d6cedb853380ed1b5b9b6979cb1a9c028353' },
    @{ name = 'octagram'; repository = 'lotem/librime-octagram'; commit = '57d18b9f58e5284bd891d559f6bdd16cf60341e9' },
    @{ name = 'predict'; repository = 'rime/librime-predict'; commit = '920bd41ebf6f9bf6855d14fbe80212e54e749791' }
  )
  foreach ($plugin in $plugins) {
    $pluginDir = Join-Path $source "plugins\$($plugin.name)"
    Checkout-Commit "https://github.com/$($plugin.repository).git" $plugin.commit $pluginDir
    git -C $pluginDir submodule update --init --recursive --depth 1
  }

  # The Lua add-on ships its embedded runtime separately; pin that source too.
  Checkout-Commit 'https://github.com/hchunhui/librime-lua.git' '9e5bb71db1544913f8005dadc3df8439c00d08b7' (Join-Path $source 'plugins\lua\thirdparty')

  $depHash = @{
    x64 = '902c07599443ac77b45247e8f08e336c4fb2fcad0f6705c894f717d9cdedd547'
    x86 = '2ef5be758c1d70c833a099d516d5b546159fbc6b2e7b49a1c75376c1e0813387'
  }
  $deps = "rime-deps-1.18.0-Windows-msvc-$Arch.7z"
  $depsArchive = Join-Path $buildDir $deps
  $depsDir = Join-Path $buildDir 'dependencies'
  Get-VerifiedArchive "https://github.com/rime/librime/releases/download/1.18.0/$deps" $depsArchive $depHash[$Arch]
  7z x $depsArchive "-o$depsDir" -y -bso0

  $boost = Join-Path $buildDir 'boost_1_92_0.7z'
  Get-VerifiedArchive 'https://archives.boost.io/release/1.92.0/source/boost_1_92_0.7z' $boost '57f2ded2390068a44d88748425067e01a8c285257a4d9611d04ade9d8ec68615'
  7z x $boost "-o$buildDir" -y -bso0
  $env:BOOST_ROOT = Join-Path $buildDir 'boost_1_92_0'

  $env:RIME_ROOT = $source
  $env:CMAKE_GENERATOR = 'Ninja'
  $env:CC = 'cl'
  $env:CXX = 'cl'
  $env:deps_install_prefix = $depsDir
  $env:rime_install_prefix = Join-Path $buildDir 'dist'
  $env:RIME_PLUGINS = ($plugins | ForEach-Object { $_.repository }) -join ' '
  if ($Enhanced) {
    Copy-Item -Recurse -LiteralPath (Join-Path $repo 'third_party\librime-ime-ort') -Destination (Join-Path $source 'plugins\ime-ort-trial')
    $env:WEASEL_ORT_SDK = & (Join-Path $repo '.github\scripts\prepare_ime_ort_assets.ps1') -BuildRoot $buildDir -ReuseVerifiedDownloads:$ReuseVerifiedDownloads
    $env:RIME_PLUGINS += ' ime-ort-trial'
  }
  # Keep upstream build.bat's static runtime and CMake flags.
  Set-Content -LiteralPath (Join-Path $source 'env.bat') -Value '@rem environment supplied by CI' -Encoding ascii
  Push-Location $source
  try {
    .\build.bat release
    if ($LASTEXITCODE -ne 0) { throw "librime build failed ($LASTEXITCODE)." }
  } finally {
    Pop-Location
  }

  $dist = $env:rime_install_prefix
  foreach ($folder in @('include', 'lib', 'opencc')) {
    New-Item -ItemType Directory -Path (Join-Path $out $folder) -Force | Out-Null
  }
  Copy-Item (Join-Path $dist 'include\rime_*.h') (Join-Path $out 'include')
  Copy-Item (Join-Path $dist 'lib\rime.dll') (Join-Path $out 'lib')
  Copy-Item (Join-Path $dist 'lib\rime.lib') (Join-Path $out 'lib')
  if ($Enhanced) {
    $enhancedAssets = Join-Path $buildDir 'ime-ort-assets'
    $hash = (Get-FileHash -LiteralPath (Join-Path $out 'lib\rime.dll') -Algorithm SHA256).Hash.ToLowerInvariant()
    Set-Content -LiteralPath (Join-Path $enhancedAssets 'engine.sha256') -Value $hash -Encoding ascii
    Copy-Item -Recurse -LiteralPath $enhancedAssets -Destination (Join-Path $out 'ime-ort-assets')
  }
  if (Test-Path (Join-Path $dist 'lib\rime.pdb')) {
    Copy-Item (Join-Path $dist 'lib\rime.pdb') (Join-Path $out 'lib')
  }
  Copy-Item (Join-Path $depsDir 'share\opencc\*') (Join-Path $out 'opencc')
  New-Item -ItemType Directory -Path $policyHeaderDir -Force | Out-Null
  Copy-Item (Join-Path $dist 'bin\rime_dict_manager.exe') $testInputs
  Copy-Item (Join-Path $source 'src\rime\algo\repeat_learning.h') $policyHeaderDir
} else {
  Write-Host "Using exactly matched $Arch core artifacts from CI cache."
}

# Run the current tests on both cold builds and cache hits.
$testDir = Join-Path $buildDir 'tests'
New-Item -ItemType Directory -Path $testDir -Force | Out-Null
Push-Location $testDir
try {
  Copy-Item (Join-Path $out 'lib\rime.dll') .
  Copy-Item (Join-Path $testInputs 'rime_dict_manager.exe') .
  $options = @('/nologo', '/std:c++17', '/EHsc', '/utf-8')
  cl.exe @options "/I$testInputs" '/Fe:policy.exe' (Join-Path $repo 'test\TestRimeRepeatLearningPolicy.cpp')
  .\policy.exe
  cl.exe @options /DRIME_IMPORTS "/I$out\include" '/Fe:trace.exe' (Join-Path $repo 'test\TestRimeRepeatLearning.cpp') /link (Join-Path $out 'lib\rime.lib')
  python (Join-Path $repo 'test\TestRimeRepeatLearning.py') --trace (Join-Path $testDir 'trace.exe') --manager (Join-Path $testDir 'rime_dict_manager.exe')
} finally {
  Pop-Location
}
