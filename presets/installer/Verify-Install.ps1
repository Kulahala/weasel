param(
 [Parameter(Mandatory=$true)][string]$InstallRoot,
 [Parameter(Mandatory=$true)][ValidateSet('amd64','x86','arm64')][string]$Architecture,
 [Parameter(Mandatory=$true)][ValidateSet('Payload','Registered')][string]$Stage,
 [string]$SystemRoot=$env:WINDIR
)
$ErrorActionPreference='Stop'
if($Architecture -eq 'arm64'){exit 0}
$map = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'verify-payload-hashes.json') -Raw | ConvertFrom-Json
$files=$map.PSObject.Properties[$Architecture].Value
function Check-Hash($path,$expected){
 if(!(Test-Path -LiteralPath $path -PathType Leaf)){throw "Missing critical installed file: $path"}
 if((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $expected){throw "File was not updated: $path"}
}
try {
 if($Stage -eq 'Payload'){
  foreach($entry in $files.PSObject.Properties){Check-Hash (Join-Path $InstallRoot $entry.Name) $entry.Value}
 } elseif($Architecture -eq 'amd64'){
  $nativeDir=Join-Path $SystemRoot 'System32'
  if(![Environment]::Is64BitProcess -and (Test-Path -LiteralPath (Join-Path $SystemRoot 'Sysnative'))){$nativeDir=Join-Path $SystemRoot 'Sysnative'}
  Check-Hash (Join-Path $nativeDir 'weasel.dll') $files.'weaselx64.dll'
  Check-Hash (Join-Path $SystemRoot 'SysWOW64\weasel.dll') $files.'weasel.dll'
 } else {
  Check-Hash (Join-Path $SystemRoot 'System32\weasel.dll') $files.'weasel.dll'
 }
 exit 0
} catch { Write-Error $_ -ErrorAction Continue; exit 1 }
