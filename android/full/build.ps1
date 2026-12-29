$ErrorActionPreference='Stop'
& "$PSScriptRoot/../build.ps1"
Set-Location $PSScriptRoot
$dir=([IO.Path]::GetFullPath("$PSScriptRoot/../build/portqt")).Replace("\","/")
python -X utf8 prepare.py $dir
if($LASTEXITCODE){throw 'prepare'}
if(!(Test-Path "$dir/build.ninja")){
cmake -S . -B $dir -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$env:QT_ANDROID/lib/cmake/Qt6/qt.toolchain.cmake" "-DQT_HOST_PATH=$env:QT_HOST_PATH" "-DANDROID_SDK_ROOT=$env:ANDROID_HOME" "-DANDROID_NDK=$env:ANDROID_NDK_ROOT" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28 -DCMAKE_BUILD_TYPE=Release
if($LASTEXITCODE){throw 'configure'}
}
cmake --build $dir --target PocketTama -j 5 -- -k 30
if($LASTEXITCODE){throw 'native'}
