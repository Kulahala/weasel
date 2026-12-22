param([string]$Profile = (Join-Path $env:APPDATA 'Rime'), [string]$ModelRoot = '', [string]$InstallRoot = '')
$ErrorActionPreference = 'Stop'
function Get-ModelEngineHash([string]$Root) {
 $marker=Join-Path $Root 'data\ime-ort-model\engine.sha256'
 if(!(Test-Path -LiteralPath $marker -PathType Leaf)){return $null}
 $hash=([IO.File]::ReadAllText($marker)).Trim()
 if($hash -notmatch '^[A-Fa-f0-9]{64}$'){return $null}
 return $hash.ToUpperInvariant()
}
# Match WeaselSetup's configured per-user directory, including new installations.
if(!$PSBoundParameters.ContainsKey('Profile')){
 $saved=(Get-ItemProperty -LiteralPath 'HKCU:\Software\Rime\Weasel' -Name RimeUserDir -ErrorAction SilentlyContinue).RimeUserDir
 if($saved){$Profile=[Environment]::ExpandEnvironmentVariables($saved)}
}
if($InstallRoot -and !(Test-Path -LiteralPath $Profile)){
 New-Item -ItemType Directory -Path $Profile -Force|Out-Null
}
$Profile=(Resolve-Path -LiteralPath $Profile).Path
if($InstallRoot){
 $InstallRoot=(Resolve-Path -LiteralPath $InstallRoot).Path
 $dll=Join-Path $InstallRoot 'rime.dll'
 if((Test-Path -LiteralPath $dll) -and (Get-FileHash -LiteralPath $dll).Hash -eq (Get-ModelEngineHash $InstallRoot)){$ModelRoot=$InstallRoot}
}

$custom=Join-Path $Profile 'rime_ice.custom.yaml'
$utf8=[System.Text.UTF8Encoding]::new($false)
$nl=[Environment]::NewLine
$old=if(Test-Path -LiteralPath $custom){[IO.File]::ReadAllText($custom)}else{'patch:'+$nl}
$begin='  # BEGIN KULAHALA EMOJI DYNAMIC'
$end='  # END KULAHALA EMOJI DYNAMIC'
$pattern='(?ms)^'+[regex]::Escape($begin)+'\r?\n.*?^'+[regex]::Escape($end)+'[ \t]*(?:\r?\n|$)'
$clean=[regex]::Replace($old,$pattern,'')
$clean=[regex]::Replace($clean,'(?m)^patch:[ \t]*\{\}[ \t]*\r?$','patch:')
if($clean -notmatch '(?m)^patch:[ \t]*(?:#.*)?\r?$'){throw 'Expected a standard patch: mapping in rime_ice.custom.yaml; no files changed.'}
if($clean -match '(?m)^\s+["'']?(schema/dependencies/@next|engine/translators/@next|engine/filters/@next|engine/filters/\+|emoji/opencc_config|emoji_dynamic_engine)["'']?\s*:'){throw 'Conflicting custom patch keys; no files changed.'}
# Detect only the currently running Weasel engine, not stale installation folders.
if(!$ModelRoot -and !$InstallRoot){
 $active=@(Get-Process WeaselServer -ErrorAction SilentlyContinue | ForEach-Object {if($_.Path){Split-Path -Parent $_.Path}} | Sort-Object -Unique)
 if($active.Count -eq 1){
  $dll=Join-Path $active[0] 'rime.dll'
  if((Test-Path -LiteralPath $dll) -and (Get-FileHash -LiteralPath $dll).Hash -eq (Get-ModelEngineHash $active[0])){$ModelRoot=$active[0]}
 }
}
$filterLines='    - lua_filter@*emoji_dynamic_rank'
$modelLine=''
$longLine=''
if($ModelRoot){
 $ModelRoot=(Resolve-Path -LiteralPath $ModelRoot).Path
 $expected=Get-ModelEngineHash $ModelRoot
 if(!$expected -or (Get-FileHash -LiteralPath (Join-Path $ModelRoot 'rime.dll')).Hash -ne $expected){throw '25M engine hash mismatch; no changes.'}
 if($clean -notmatch 'translator/enable_long_correction'){$longLine='  "translator/enable_long_correction": true'+$nl}
 if($clean -notmatch 'translator/max_sentences'){$longLine+='  "translator/max_sentences": 5'+$nl}
 foreach($mfile in @('data\ime-ort-model\lm_step.ort','data\ime-ort-model\vocab.tsv','ime-ort-runtime\onnxruntime.dll')){
  if(!(Test-Path -LiteralPath (Join-Path $ModelRoot $mfile) -PathType Leaf)){throw "Missing model asset: $mfile"}
 }
 $baseSchema=Join-Path $Profile 'rime_ice.schema.yaml'
 if(!(Test-Path -LiteralPath $baseSchema)){$baseSchema=Join-Path $ModelRoot 'data\rime_ice.schema.yaml'}
 $baseText=[IO.File]::ReadAllText($baseSchema)
 $customFilters=$clean -match '(?m)^  ["'']?engine/filters["'']?:'
 $effectiveHasModel=if($customFilters){$clean -match 'ime_ort_trial_filter@ime_ort_trial_filter'}else{$baseText -match 'ime_ort_trial_filter@ime_ort_trial_filter'}
 if(!$effectiveHasModel){$filterLines='    - ime_ort_trial_filter@ime_ort_trial_filter'+$nl+$filterLines}
 if($clean -notmatch 'ime_ort_trial_filter/model' -and $baseText -notmatch '(?m)^ime_ort_trial_filter:'){$modelLine='  "ime_ort_trial_filter/model": ime-ort-model/lm_step.ort'+$nl}
}
$block=@"
$begin
  "schema/dependencies/@next": emoji_dynamic
  "engine/translators/@next": lua_translator@*emoji_dynamic
  "engine/filters/+":
$filterLines
$modelLine$longLine  "emoji/opencc_config": emoji_dynamic_legacy.json
  emoji_dynamic_engine:
    dictionary: emoji_dynamic
    prism: emoji_dynamic
    enable_user_dict: true
    enable_completion: false
    enable_word_completion: false
    enable_correction: false
    max_sentences: 0
    initial_quality: 1.2
$end
"@
$m=[regex]::Match($clean,'(?m)^patch:[^\r\n]*\r?\n')
if(!$m.Success){throw 'Missing patch body.'}
$tail=$clean.Substring($m.Index+$m.Length)
$next=[regex]::Match($tail,'(?m)^[A-Za-z_][^:\r\n]*:')
$pos=if($next.Success){$m.Index+$m.Length+$next.Index}else{$clean.Length}
$before=$clean.Substring(0,$pos).TrimEnd([char]13,[char]10)
$after=$clean.Substring($pos)
$new=$before+$nl+$block+$nl+$after
$assets=Join-Path $PSScriptRoot 'assets'
$files=@('emoji_dynamic.dict.yaml','emoji_dynamic.schema.yaml','lua\emoji_dynamic.lua','lua\emoji_dynamic_codes.lua','lua\emoji_dynamic_rank.lua','opencc\emoji_dynamic_legacy.json')
foreach($file in $files){if(!(Test-Path -LiteralPath (Join-Path $assets $file) -PathType Leaf)){throw "Missing asset $file"}}
$hanDest=Join-Path $Profile 'lua\single_char_han_first.lua'
$hanSource=Join-Path $assets 'lua\single_char_han_first.lua'
$hanNew=[IO.File]::ReadAllText($hanSource)
if(Test-Path -LiteralPath $hanDest){
 $hanOld=[IO.File]::ReadAllText($hanDest)
 $oldCondition="if has_han(cand.text) and not cand.text:match('^[A-Za-z0-9]') then"
 $newCondition="if cand.type:match('^emoji_dynamic_') or (has_han(cand.text) and not cand.text:match('^[A-Za-z0-9]')) then"
 if($hanOld.Contains($newCondition)){$hanNew=$hanOld}
 elseif($hanOld.Contains($oldCondition)){$hanNew=$hanOld.Replace($oldCondition,$newCondition)}
 else{throw 'Unknown single_char_han_first.lua customization; no files changed.'}
}
$backup=Join-Path $env:LOCALAPPDATA ('WeaselEmojiDynamic\config-'+(Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
New-Item -ItemType Directory -Path $backup -Force|Out-Null
if(Test-Path -LiteralPath $custom){Copy-Item -LiteralPath $custom -Destination (Join-Path $backup 'rime_ice.custom.yaml')}
foreach($file in $files){
 $dest=Join-Path $Profile $file
 if(Test-Path -LiteralPath $dest){
  $b=Join-Path $backup $file;New-Item -ItemType Directory -Path (Split-Path -Parent $b) -Force|Out-Null
  Copy-Item -LiteralPath $dest -Destination $b -Force
 }
 New-Item -ItemType Directory -Path (Split-Path -Parent $dest) -Force|Out-Null
 Copy-Item -LiteralPath (Join-Path $assets $file) -Destination $dest -Force
}
$others=Join-Path $Profile 'opencc\others.txt'
if(!(Test-Path -LiteralPath $others)){Copy-Item -LiteralPath (Join-Path $assets 'opencc\others.txt') -Destination $others}
if(Test-Path -LiteralPath $hanDest){
 New-Item -ItemType Directory -Path (Join-Path $backup 'lua') -Force|Out-Null
 Copy-Item -LiteralPath $hanDest -Destination (Join-Path $backup 'lua\single_char_han_first.lua') -Force
}
New-Item -ItemType Directory -Path (Split-Path -Parent $hanDest) -Force|Out-Null
[IO.File]::WriteAllText($hanDest,$hanNew,$utf8)
[IO.File]::WriteAllText($custom,$new,$utf8)
Write-Host "Emoji dynamic configuration installed in $Profile. Redeploy Rime from the language-bar menu. Original config only: $backup"
