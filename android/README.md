# PocketTama for Android

[Download RC137 Preview 05](https://github.com/Ready500/PocketTama/releases/tag/android-v0.2.0-rc137-preview05) for Android 9 or later on ARM64. The [Callback RPM](https://github.com/Ready500/PocketTama/releases/tag/v0.2.0-rc138) has its own release.

Install the APK over Preview 04 to retain app data. Back up your saves before testing. Open **V-Pet Library → ☰ → New V-Pet** and import your own matching firmware. No firmware is included.

Camera access is used for Pix photos. Allow notifications for care calls. Android may delay background checks during deep sleep. Forced background operation can increase battery use. This is a debug-signed test build. Choose **Return to Home** to minimize the app. If Android terminates the entire process, reopen PocketTama to resume from your save. A restarted service can prompt you to reopen the app, but cannot restore a running session by itself.

Preview 05 uses the bundled Qt JPEG decoder to open saved Pix album photos. The app keeps care notifications separate, detects screen changes and uses camera rotation metadata. Color Tamagotchi save exports are read back for verification when the document provider allows it. Keep the original save if verification fails.

## Build on Windows

Use PowerShell 7, Python 3, JDK 17, Gradle 8.14.3, CMake 3.31, Ninja, Android SDK 36 with Build Tools 36.0.0, NDK 27.2.12479018 and Qt 6.10.3 for Windows and Android ARM64 with Multimedia and SVG. Gradle downloads Chaquopy 17 and Python 3.13 dependencies.

Set JAVA_HOME, ANDROID_HOME, ANDROID_NDK_ROOT, QT_HOST_PATH and QT_ANDROID to the respective installation directories. QT_ANDROID points to the android_arm64_v8a kit. Add Java, Python, Gradle, CMake, Ninja and the Qt host bin directory to PATH. From the repository root run each command in a fresh shell or use the following block.

~~~powershell
$root = $PWD.Path
& "$root/android/full/build.ps1"
& "$root/android/full/deploy.ps1"
Set-Location $root
python android/full/check_apk.py android/build/portqt/android-build/build/outputs/apk/debug/android-build-debug.apk
~~~

The build uses the shared RC137 sources and generates Qt 6 adapters under android/build. The Android activity, service and document picker are in full/Host.java. The Pix worker uses a local socket to communicate with Qt. Run android/full/test_layout.ps1 after building for the offscreen layout checks. A local debug key cannot update an APK signed with a different key.
