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
Native Qt Quick application with integrated Tamagotchi and Digimon cores.
All firmware and required ROM artwork are supplied by the user.

%prep
%autosetup -n %{name}-%{version}

%build
%qmake5 CONFIG+=sailfish
%make_build

%install
%qmake5_install

%files
%license LICENSE backends/digicolr/LICENSE.unspdefs
%doc README.md THIRD_PARTY_NOTICES.md
%{_bindir}/harbour-tamaemu
%{_datadir}/applications/harbour-tamaemu.desktop
%{_datadir}/icons/hicolor/86x86/apps/harbour-tamaemu.png
