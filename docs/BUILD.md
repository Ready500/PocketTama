# Build and installation

## Qt 5 desktop build

You need qmake, a C11 compiler, a C++14 compiler, and Qt 5 with Core, GUI, Quick, QML, Multimedia, SVG and XML. The integration tests also need Qt Test. Run qmake from the source directory or a separate build directory.

```sh
qmake /path/to/TamaEMU-Ultimate/harbour-tamaemu.pro CONFIG+=release
make -j4
./harbour-tamaemu
```

On Windows, use `mingw32-make` with Qt for MinGW. Make sure your PATH contains the bin directories for the matching Qt and compiler versions.

## Sailfish OS

Install the [Sailfish SDK](https://docs.sailfishos.org/Tools/Sailfish_SDK/Installation/) with a working Build Engine. In Qt Creator or sfdk, select a target for the device's userspace architecture and OS version. On the Callback, check `rpm --eval '%{_arch}'` and `/etc/os-release` if developer access is available.

```sh
sfdk tools list
sfdk -c target=<installed-target> build
```

The spec file in `rpm/` enables `CONFIG+=sailfish`. A successful build writes the RPM to `RPMS/`. Use an SDK emulator with the appropriate target and architecture, or install the matching RPM on the device using its package manager or developer installation workflow. The Callback's installation workflow still needs a hardware test. [Official SDK packaging steps](https://docs.sailfishos.org/Tools/Sailfish_SDK/Building_packages/)

The package installs the binary, desktop entry and launcher icon. Standard package removal preserves the private application data directory. For launch problems, check the SDK run log or system journal. Key logging records Qt key codes, scan codes and virtual key codes in the Qt log.
