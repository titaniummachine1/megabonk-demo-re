$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$repo = Split-Path -Parent $root
$gpp = (Get-Command g++).Source
$gcc = (Get-Command gcc).Source
$obj  = Join-Path $root 'obj_full'
New-Item -ItemType Directory -Force -Path $obj | Out-Null
$imgui = Join-Path $repo 'third_party\imgui'
$mh    = Join-Path $repo 'third_party\minhook'
$mhInc = Join-Path $mh 'include'
if (-not (Test-Path $mhInc)) { $mhInc = Join-Path $mh 'src' }

function Run($exe, $argList) {
    Write-Host "> $exe $($argList -join ' ')"
    & $exe @argList
    if ($LASTEXITCODE -ne 0) { throw "command failed ($LASTEXITCODE): $exe" }
}

# --- MinHook (C) ---
$mhSrc = Join-Path $mh 'src'
$mhIncArgs = @('-I', $mhInc, '-I', $mhSrc, '-I', (Join-Path $mhSrc 'hde'))
Run $gcc (@('-O2','-c',(Join-Path $mhSrc 'buffer.c'),'-o',(Join-Path $obj 'mh_buffer.o')) + $mhIncArgs)
Run $gcc (@('-O2','-c',(Join-Path $mhSrc 'hook.c'),   '-o',(Join-Path $obj 'mh_hook.o'))   + $mhIncArgs)
Run $gcc (@('-O2','-c',(Join-Path $mhSrc 'trampoline.c'),'-o',(Join-Path $obj 'mh_tramp.o')) + $mhIncArgs)
Run $gcc (@('-O2','-c',(Join-Path $mhSrc 'hde\hde64.c'),'-o',(Join-Path $obj 'mh_hde64.o')) + $mhIncArgs)

# --- Dear ImGui ---
$imguiSrc = @(
    (Join-Path $imgui 'imgui.cpp'),
    (Join-Path $imgui 'imgui_draw.cpp'),
    (Join-Path $imgui 'imgui_tables.cpp'),
    (Join-Path $imgui 'imgui_widgets.cpp'),
    (Join-Path $imgui 'backends\imgui_impl_dx11.cpp'),
    (Join-Path $imgui 'backends\imgui_impl_win32.cpp')
)
$imguiInc = @('-I', $imgui, '-I', (Join-Path $imgui 'backends'))
$imguiObjs = @()
foreach ($src in $imguiSrc) {
    $name = [IO.Path]::GetFileNameWithoutExtension($src) + '.o'
    $outObj = Join-Path $obj $name
    Run $gpp (@('-O2','-std=c++17','-c',$src,'-o',$outObj) + $imguiInc)
    $imguiObjs += $outObj
}

# --- overlay_full.cpp ---
$overlayObj = Join-Path $obj 'overlay_full.o'
Run $gpp (@('-O2','-std=c++17','-Wall','-Wno-unused-variable','-c',(Join-Path $root 'overlay_full.cpp'),'-o',$overlayObj,
            '-I',$imgui,'-I',(Join-Path $imgui 'backends'),'-I',$mhInc,'-I',$mhSrc,'-I',$root))

# --- link DLL ---
$allObjs = @($overlayObj) + $imguiObjs + @(
    (Join-Path $obj 'mh_buffer.o'), (Join-Path $obj 'mh_hook.o'),
    (Join-Path $obj 'mh_tramp.o'),  (Join-Path $obj 'mh_hde64.o')
)
$dll = Join-Path $root 'megabonk_overlay_full.dll'
Run $gpp (@('-shared','-o',$dll) + $allObjs + @(
    '-ld3d11','-ldxgi','-ld3dcompiler','-luser32','-lgdi32','-ldwmapi','-lpsapi',
    '-static','-static-libgcc','-static-libstdc++'
))
Write-Host "built: $dll"
