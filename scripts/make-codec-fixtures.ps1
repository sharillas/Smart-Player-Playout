# Gera ficheiros de teste MINUSCULOS (64x64, 2 s) para os testes de analise de media.
# Usa o ffmpeg de third_party\ffmpeg\bin. Corre uma vez; os ficheiros ficam em tests\fixtures\.
# Nada aqui e pesado: cada ficheiro tem poucos KB e cada comando usa uma so thread.
# Opcional: -Only nome1,nome2 gera so esses ficheiros (os outros ficam como estao).
param([string[]]$Only = @())
$ErrorActionPreference = 'Continue'
$root = Split-Path -Parent $PSScriptRoot
$ffmpeg = Join-Path $root 'third_party\ffmpeg\bin\ffmpeg.exe'
$out = Join-Path $root 'tests\fixtures'
if (-not (Test-Path $ffmpeg)) { Write-Error "ffmpeg nao encontrado: $ffmpeg (corre scripts\fetch-deps.ps1)"; exit 1 }
New-Item -ItemType Directory -Force -Path $out | Out-Null

$video = @('-f', 'lavfi', '-i', 'testsrc2=size=64x64:rate=25:duration=2')
$audio = @('-f', 'lavfi', '-i', 'sine=frequency=440:duration=2', '-ar', '8000')
# Clips ainda mais pequenos para os codecs so de fotogramas completos (10 fotogramas).
$tiny = @('-f', 'lavfi', '-i', 'testsrc2=size=64x64:rate=10:duration=1')
# O DNxHR exige pelo menos 256x120.
$tinyHd = @('-f', 'lavfi', '-i', 'testsrc2=size=256x128:rate=10:duration=1')
# 640x360, 10 fotogramas: o D3D11VA recusa clips minusculos (64x64), por isso os testes de hardware usam estes.
# NUNCA gerar clips grandes aqui (4K, muitos segundos): um teste desses ja esgotou os recursos deste PC.
$hd = @('-f', 'lavfi', '-i', 'testsrc2=size=640x360:rate=10:duration=1')
$base = @('-y', '-v', 'error', '-hide_banner', '-threads', '1')

function Make([string]$name, [string[]]$inputArgs, [string[]]$codecArgs) {
    if ($Only.Count -gt 0 -and ($Only -notcontains $name)) { return }
    $file = Join-Path $out $name
    if (Test-Path $file) { Remove-Item $file -Force }
    & $ffmpeg @base @inputArgs @codecArgs $file 2>&1 | ForEach-Object { Write-Host "  ($name) $_" }
}

Make 'h264.mp4'  $video @('-c:v', 'libopenh264', '-pix_fmt', 'yuv420p')
Make 'hevc.mp4'  $video @('-c:v', 'libkvazaar', '-pix_fmt', 'yuv420p')
Make 'h264_hd.mp4' $hd @('-c:v', 'libopenh264', '-b:v', '300k', '-pix_fmt', 'yuv420p')
Make 'hevc_hd.mp4' $hd @('-c:v', 'libkvazaar', '-b:v', '300k', '-pix_fmt', 'yuv420p')
Make 'av1.mp4'   $video @('-c:v', 'libaom-av1', '-cpu-used', '8', '-crf', '40', '-b:v', '0', '-pix_fmt', 'yuv420p')
Make 'vp9.webm'  $video @('-c:v', 'libvpx-vp9', '-deadline', 'realtime', '-cpu-used', '8', '-pix_fmt', 'yuv420p')
Make 'prores422.mov' $tiny @('-c:v', 'prores_ks', '-profile:v', '2', '-pix_fmt', 'yuv422p10le')
Make 'prores4444_alpha.mov' $tiny @('-vf', 'format=yuva444p10le', '-c:v', 'prores_ks', '-profile:v', '4')
Make 'dnxhr.mov' $tinyHd @('-c:v', 'dnxhd', '-profile:v', 'dnxhr_hq', '-pix_fmt', 'yuv422p')
Make 'mjpeg.mov' $tiny @('-c:v', 'mjpeg', '-q:v', '5', '-pix_fmt', 'yuvj422p')
Make 'hap.mov'       $tiny @('-c:v', 'hap', '-format', 'hap')
Make 'hap_alpha.mov' $tiny @('-c:v', 'hap', '-format', 'hap_alpha')
Make 'hap_q.mov'     $tiny @('-c:v', 'hap', '-format', 'hap_q')
# HAP com 4 chunks Snappy (a descompressao reparte-se por threads) e HAP sem compressao.
Make 'hap_chunks.mov' $tiny @('-c:v', 'hap', '-format', 'hap_alpha', '-chunks', '4', '-compressor', 'snappy')
Make 'hap_none.mov'   $tiny @('-c:v', 'hap', '-format', 'hap', '-compressor', 'none')
# Tempos irregulares (como videos da web): intervalos de 60 ms e 20 ms alternados.
# (settb primeiro: a base de tempo do filtro e 1/25 e os tempos fraccionados seriam arredondados.)
Make 'vfr.mp4' $video @('-vf', "settb=1/90000,setpts='(N*0.04+0.02*mod(N,2))/TB'", '-c:v', 'libopenh264', '-pix_fmt', 'yuv420p',
                         '-fps_mode', 'passthrough', '-enc_time_base', '1/90000', '-video_track_timescale', '90000')
# Fase D (otimizar video): dimensao que nao e multiplo de 4, alfa so a metade esquerda e clips com audio.
$odd = @('-f', 'lavfi', '-i', 'testsrc2=size=62x34:rate=10:duration=1')
$tinyAv = $tiny + @('-f', 'lavfi', '-i', 'sine=frequency=440:duration=1')
Make 'odd_62x34.mp4' $odd @('-c:v', 'libopenh264', '-pix_fmt', 'yuv420p')
Make 'prores4444_halfalpha.mov' $tiny @('-vf', "format=yuva444p10le,geq=lum='lum(X,Y)':cb='cb(X,Y)':cr='cr(X,Y)':a='if(lt(X,32),0,1023)'",
                                        '-c:v', 'prores_ks', '-profile:v', '4')
Make 'av_aac.mp4' $tinyAv @('-c:v', 'libopenh264', '-pix_fmt', 'yuv420p', '-c:a', 'aac', '-ar', '48000')
Make 'av_opus.mkv' $tinyAv @('-c:v', 'libopenh264', '-pix_fmt', 'yuv420p', '-c:a', 'libopus', '-ar', '48000')
Make 'tone.wav' $audio @('-c:a', 'pcm_s16le')
Make 'tone.mp3' $audio @('-c:a', 'libmp3lame')
Make 'still.png' $tiny @('-frames:v', '1')

# Caminho com acentos e espacos (o nome e montado por codigos para nao depender da codificacao deste ficheiro).
$accented = 'Jingle A' + [char]0x00E7 + [char]0x00E3 + 'o 01.mp4'
$h264 = Join-Path $out 'h264.mp4'
if (Test-Path $h264) { Copy-Item $h264 (Join-Path $out $accented) -Force }

Write-Host ''
Write-Host 'Ficheiros gerados:'
$expected = @('h264.mp4', 'hevc.mp4', 'h264_hd.mp4', 'hevc_hd.mp4', 'av1.mp4', 'vp9.webm', 'prores422.mov', 'prores4444_alpha.mov', 'dnxhr.mov',
              'mjpeg.mov', 'hap.mov', 'hap_alpha.mov', 'hap_q.mov', 'hap_chunks.mov', 'hap_none.mov', 'vfr.mp4', 'tone.wav', 'tone.mp3', 'still.png', $accented,
              'odd_62x34.mp4', 'prores4444_halfalpha.mov', 'av_aac.mp4', 'av_opus.mkv')
$missing = @()
foreach ($n in $expected) {
    $p = Join-Path $out $n
    if ((Test-Path $p) -and ((Get-Item $p).Length -gt 0)) { Write-Host ("  {0,-26} {1,8} bytes" -f $n, (Get-Item $p).Length) }
    else { $missing += $n }
}
Write-Host ''
Write-Host 'Sem amostra (nao foi possivel gerar com esta build do ffmpeg):'
foreach ($n in $missing) { Write-Host "  $n" }
Write-Host '  NotchLC, DXV (a build nao tem codificador: usar ficheiros reais em tests\fixtures\client\ ou tests\NotchLC\)'
