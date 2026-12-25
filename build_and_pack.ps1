$ErrorActionPreference = "Stop"

$ndk = "C:\Android\sdk\ndk\28.2.13676358\toolchains\llvm\prebuilt\windows-x86_64\bin"
$clangxx = Join-Path $ndk "aarch64-linux-android30-clang++.cmd"
$readelf = Join-Path $ndk "llvm-readelf.exe"

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$src  = Join-Path $root "src\main.cpp"
$mod  = Join-Path $root "module"
$outSo = Join-Path $mod "zygisk\arm64-v8a.so"
$propText = Get-Content (Join-Path $mod "module.prop") -Raw
$verMatch = [regex]::Match($propText, '(?m)^version=(.+)$')
$ver = if ($verMatch.Success) { $verMatch.Groups[1].Value.Trim() } else { "v1.1.0-beta.1" }
$releaseDir = Join-Path $root "Releases"
$outZip = Join-Path $releaseDir "LYBFGVideoGuard_lybfg_douyin_fix_$ver.zip"

New-Item -ItemType Directory -Force -Path (Join-Path $mod "zygisk") | Out-Null
New-Item -ItemType Directory -Force -Path $releaseDir | Out-Null

Write-Host "[1/3] Compiling arm64-v8a.so..."
& $clangxx -O2 -shared -fPIC -std=c++17 -fno-exceptions -fno-rtti -nostdlib++ `
  -fvisibility=hidden -Wall -Wextra "-Wl,--exclude-libs,ALL" "-Wl,-s" `
  $src -llog -ldl -o $outSo
if ($LASTEXITCODE -ne 0) { throw "Compilation failed" }

Write-Host "[2/3] Verifying ELF dependencies & exported symbols..."
$needed = (& $readelf -d $outSo) -match "NEEDED"
$needed | ForEach-Object { Write-Host "  $_" }
if (($needed -join "`n") -match "libc\+\+_shared") {
  throw "ERROR: libc++_shared.so dependency detected! Zygote dlopen will fail."
}
$dynSyms = (& $readelf --dyn-syms $outSo)
$expMod = $dynSyms -match "zygisk_module_entry"
$expCmp = $dynSyms -match "zygisk_companion_entry"
if (-not $expMod) { throw "ERROR: zygisk_module_entry symbol missing!" }
if (-not $expCmp) { throw "ERROR: zygisk_companion_entry symbol missing!" }
Write-Host "  $expMod"
Write-Host "  $expCmp"

# Guard against accidentally packing screenshots/archives/backups into module zip
$badFiles = Get-ChildItem -Recurse $mod -File | Where-Object { $_.Extension -match '^\.(png|jpg|jpeg|webp|gif|mp4|apk|zip|bak)$' }
if ($badFiles) {
  $names = ($badFiles | ForEach-Object { $_.FullName }) -join ", "
  throw "ERROR: unexpected media/archive file inside module/: $names"
}

Write-Host "[3/3] Packing standard Magisk/KSU/APatch zip..."
if (Test-Path $outZip) { Remove-Item -Force $outZip }
# Create standard META-INF for legacy Magisk compatibility alongside customize.sh
$metaDir = Join-Path $mod "META-INF\com\google\android"
New-Item -ItemType Directory -Force -Path $metaDir | Out-Null
Set-Content -Path (Join-Path $metaDir "updater-script") -Value "#MAGISK" -NoNewline -Encoding ASCII
$updateBinary = @'
#!/sbin/sh
umask 022
ui_print() { echo "$1"; }
OUTFD=$2
ZIPFILE=$3
mount /data 2>/dev/null
[ -f /data/adb/magisk/util_functions.sh ] || { ui_print "! Please install Magisk v20.4+"; exit 1; }
. /data/adb/magisk/util_functions.sh
[ $MAGISK_VER_CODE -lt 20400 ] && { ui_print "! Please install Magisk v20.4+"; exit 1; }
install_module
exit 0
'@
[System.IO.File]::WriteAllText((Join-Path $metaDir "update-binary"), ($updateBinary -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))

# Pack with forward slashes via Python zipfile for cross-platform Android unzip safety.
# Normalize LF for shell/prop/config text files so Windows CRLF edits never break Android sh.
python -c @"
import zipfile, os
mod_dir = r'$mod'
out_zip = r'$outZip'
lf_exts = ('.sh', '.prop', '.txt')
with zipfile.ZipFile(out_zip, 'w', zipfile.ZIP_DEFLATED) as z:
    for dp, _, fns in os.walk(mod_dir):
        for fn in fns:
            full = os.path.join(dp, fn)
            rel = os.path.relpath(full, mod_dir).replace('\\\\', '/')
            if fn.endswith(lf_exts) or fn in ('update-binary', 'updater-script'):
                with open(full, 'rb') as f:
                    data = f.read().replace(b'\r\n', b'\n')
                z.writestr(rel, data)
            else:
                z.write(full, rel)
print('Packed:', out_zip, os.path.getsize(out_zip), 'bytes')
"@
