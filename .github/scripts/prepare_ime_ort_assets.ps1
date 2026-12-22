param(
  [Parameter(Mandatory)][string] $BuildRoot,
  [switch] $ReuseVerifiedDownloads
)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$assets = New-Item -ItemType Directory -Force -Path (Join-Path $BuildRoot 'ime-ort-assets')
$downloads = New-Item -ItemType Directory -Force -Path (Join-Path $BuildRoot 'ime-ort-downloads')
$model = New-Item -ItemType Directory -Force -Path (Join-Path $assets.FullName 'model')
$runtime = New-Item -ItemType Directory -Force -Path (Join-Path $assets.FullName 'runtime')
function Confirm-Sha256([string] $Path, [string] $Expected) {
  if ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -ine $Expected) {
    throw "Unexpected SHA-256: $Path"
  }
}
function Receive-Verified([string] $Uri, [string] $Path, [string] $Expected) {
  if (-not ($ReuseVerifiedDownloads -and (Test-Path -LiteralPath $Path))) {
    Invoke-WebRequest -Uri $Uri -OutFile $Path
  }
  Confirm-Sha256 $Path $Expected
}
$ort = 'onnxruntime-win-x64-1.32.0'
$sdkZip = Join-Path $downloads.FullName "$ort.zip"
Receive-Verified "https://github.com/microsoft/onnxruntime/releases/download/v1.32.0/$ort.zip" $sdkZip 'AAA1D04FCF86BD31E84B90BC0CBDE80E632BD0720DCC5D8BA05C4FE45C09D127'
# Extract every time from the hash-verified SDK. Do not trust loose cached SDK headers.
Expand-Archive -LiteralPath $sdkZip -DestinationPath $downloads.FullName -Force
$sdk = Join-Path $downloads.FullName $ort
$runtimePins = @{
  'onnxruntime.dll' = '348C3D29D6995EEE37E3451825EADDB7EA7400BE3AFDA6CA2286B12BC775F042'
  'LICENSE' = 'C250D6278F0B47A6439FB7592B08B58A55EB9F535AA49A1DB63211C3F982B674'
  'ThirdPartyNotices.txt' = 'BF8073FD6A112AC2A656BB60799652127E881689E51D37AD20DF446CD5188B2D'
}
foreach ($item in $runtimePins.GetEnumerator()) {
  $relative = if ($item.Key -eq 'onnxruntime.dll') { 'lib\onnxruntime.dll' } else { $item.Key }
  $source = Join-Path $sdk $relative
  Confirm-Sha256 $source $item.Value
  Copy-Item -LiteralPath $source -Destination (Join-Path $runtime.FullName $item.Key)
}
$base = 'https://github.com/metasequoiaime/chinese-ime-lm/releases/download/rerank-v2'
foreach ($asset in @(
  @{Source='rerank-8x448.ort'; Name='lm_step.ort'; Hash='827D9ECAE4FDFB8AC06D15FBCEF827705A55F72EA5E39C96F805F2F1350EE58F'},
  @{Source='rerank-8x448.model.json'; Name='model.json'; Hash='FDEB4F150FD6A9F937B130CCEF4F3248436A9B783202E125FD0A2D1FE3661283'},
  @{Source='rerank-8x448.vocab.json'; Name='vocab.json'; Hash='D7FB2E70DE9F0C2C65B822A8FBF604655BFEF6D0DCD8F1975D73F1CD5EA7F038'}
)) {
  $download = Join-Path $downloads.FullName $asset.Source
  Receive-Verified "$base/$($asset.Source)" $download $asset.Hash
  Copy-Item -LiteralPath $download -Destination (Join-Path $model.FullName $asset.Name)
}
foreach ($item in @{
  LICENSE='CFC7749B96F63BD31C3C42B5C471BF756814053E847C10F3EB003417BC523D30'
  NOTICE='E120D424D4D7D8CC006C7ADCD02A748E83A07CDAE8F35F31FEFD431E56168D1E'
}.GetEnumerator()) {
  $source = Join-Path $repo "third_party\ime-ort-model\$($item.Key)"
  Confirm-Sha256 $source $item.Value
  Copy-Item -LiteralPath $source -Destination (Join-Path $model.FullName $item.Key)
}
$vocab = Join-Path $model.FullName 'vocab.tsv'
python -c "import json,sys; from pathlib import Path; data=json.loads(Path(sys.argv[1]).read_text(encoding='utf-8')); Path(sys.argv[2]).write_bytes(''.join(f'{ord(t)} {i}\r\n' for i,t in enumerate(data['tokens']) if len(t)==1).encode('utf-8'))" (Join-Path $model.FullName 'vocab.json') $vocab
Confirm-Sha256 $vocab 'C220DD9E3A00C248DEA92730A57CC8485A1415A89A2B5069B9B8639DC61DDB62'
Write-Output $sdk
