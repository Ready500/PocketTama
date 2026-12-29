$ErrorActionPreference="Stop"
Set-Location $PSScriptRoot
$src='../backends/tamagotchi-pix'
New-Item -ItemType Directory -Force generated/python,generated/libs/arm64-v8a | Out-Null
foreach ($file in Get-ChildItem "$src/*.py") {
    $s=[IO.File]::ReadAllText($file.FullName)
    switch($file.Name) {
        'pix_cpu.py' { $s=$s -replace '(?m)^lib = c.CDLL.*$', 'lib = c.CDLL(__import__("os").environ["PIX_LIBRARY"])' }
        'instruction_gate.py' { $s=$s -replace '(?m)^        library = Path\(__file__\).*$', '        library = Path(__import__("os").environ["PIX_LIBRARY"])' }
        'boot_probe.py' { $s=$s.Replace('qt_output = sys.stdout.buffer','qt_output = None').Replace('sys.stdout = sys.stderr','pass') }
    }
    [IO.File]::WriteAllText("$PWD/generated/python/$($file.Name)",$s)
}
$cc="$env:ANDROID_NDK_ROOT\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe"
& $cc --target=aarch64-linux-android28 -O3 -ffp-contract=off -fPIC -shared '-Wl,-z,max-page-size=16384' "$src/instruction_gate.c" -lm -o generated/libs/arm64-v8a/libpix.so
if ($LASTEXITCODE) {throw 'Pix compile failed'}
