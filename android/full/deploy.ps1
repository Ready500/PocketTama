$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
$dir=([IO.Path]::GetFullPath("$PSScriptRoot/../build/portqt")).Replace("\","/")
$apk="$dir/android-build"
New-Item -ItemType Directory -Force "$apk/libs/arm64-v8a" | Out-Null
Copy-Item "$dir/libPocketTama_arm64-v8a.so" "$apk/libs/arm64-v8a/"
androiddeployqt.exe --input "$dir/android-PocketTama-deployment-settings.json" --output $apk --android-platform android-36 --aux-mode
if($LASTEXITCODE){throw 'deploy'}
Set-Location $apk
Copy-Item "$dir/package/*" . -Recurse -Force
(Get-Content AndroidManifest.xml -Raw).Replace('-- %%INSERT_APP_LIB_NAME%% --','PocketTama').Replace('-- %%INSERT_APP_ARGUMENTS%% --','') | Set-Content AndroidManifest.xml
@"
android.useAndroidX=true
org.gradle.jvmargs=-Xmx2500m -Dfile.encoding=UTF-8
qtGradlePluginType=com.android.application
qtAndroidDir=$($env:QT_ANDROID.Replace('\','/'))/src/android/java
androidPackageName=org.ready500.pockettama
androidBuildToolsVersion=36.0.0
androidCompileSdkVersion=android-36
androidNdkVersion=27.2.12479018
qtMinSdkVersion=28
qtTargetSdkVersion=36
qtTargetAbiList=arm64-v8a
"@ | Set-Content gradle.properties
gradle.bat assembleDebug --max-workers=3
if($LASTEXITCODE){throw 'Gradle failed'}
