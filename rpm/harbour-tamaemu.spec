%global _datadir /usr/share
%global _defaultdocdir %{_datadir}/doc
%global _defaultlicensedir %{_datadir}/licenses

Name:       harbour-tamaemu
Version:    0.2.0
Release:    0.22.rc22
Summary:    Native Tamagotchi and Digimon emulator for Sailfish OS
License:    GPL-3.0-or-later
URL:        https://github.com/mameise/TamaEmu_Android
Source0:    %{name}-%{version}.tar.bz2
BuildRequires: pkgconfig(Qt5Quick)
BuildRequires: pkgconfig(Qt5Multimedia)
BuildRequires: pkgconfig(Qt5Svg)
BuildRequires: pkgconfig(Qt5Xml)
BuildRequires: pkgconfig(sailfishapp)
Requires:   sailfishsilica-qt5
Requires:   qt5-qtmultimedia-plugin-audio-pulseaudio
Requires:   nemo-qml-plugin-notifications-qt5
Requires:   nemo-qml-plugin-dbus-qt5
Requires:   libkeepalive

%description
Native Qt Quick application with S1C33 and MAME Digimon backends.
All firmware and required ROM artwork are supplied by the user.

%prep
%autosetup -n %{name}-%{version}

%build
%qmake5 CONFIG+=sailfish
%make_build

%install
%qmake5_install
install -Dm755 engine/tamaemu-mame %{buildroot}%{_libexecdir}/harbour-tamaemu/mame

%files
%license LICENSE
%license engine/COPYING
%doc README.md THIRD_PARTY_NOTICES.md
%{_bindir}/harbour-tamaemu
%{_libexecdir}/harbour-tamaemu
%{_datadir}/applications/harbour-tamaemu.desktop
%{_datadir}/icons/hicolor/86x86/apps/harbour-tamaemu.png
