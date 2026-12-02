Name: digicolr-viewer
Version: 0.1.0
Release: 1
Summary: Digital Monster Color LCD and keypad test viewer
License: GPL-3.0-or-later
BuildRequires: pkgconfig(Qt5Quick)
%description
Native Qt Quick test viewer for a separate MAME digicolr process.

%build
%qmake5
%make_build

%install
%qmake5_install

%files
/usr/bin/digicolr-viewer
