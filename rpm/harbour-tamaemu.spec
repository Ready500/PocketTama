%global _datadir /usr/share
%global _defaultdocdir %{_datadir}/doc
%global _defaultlicensedir %{_datadir}/licenses
# Pillow is only the desktop fallback. The device uses libturbojpeg.
%global __requires_exclude ^python3dist\\(pillow\\)$

Name:       harbour-pockettama
Version:    0.2.0
Release:    0.138.rc138
Summary:    Pocket Tama - Tamagotchi and Digimon emulator for Sailfish OS
# Replace existing installations while retaining their desktop and sandbox IDs.
Obsoletes:  harbour-tamaemu < %{version}-%{release}
Provides:   harbour-tamaemu = %{version}-%{release}
License:    GPL-3.0-or-later
URL:        https://github.com/Ready500/PocketTama
Source0:    %{name}-%{version}.tar.bz2
BuildRequires: pkgconfig(Qt5Quick)
BuildRequires: pkgconfig(Qt5Multimedia)
BuildRequires: pkgconfig(Qt5Svg)
BuildRequires: pkgconfig(Qt5Xml)
BuildRequires: pkgconfig(sailfishapp)
BuildRequires: python3-base
Requires:   sailfishsilica-qt5
Requires:   qt5-qtdeclarative-import-multimedia
Requires:   qt5-qtmultimedia-plugin-mediaservice-gstcamerabin
Requires:   qt5-qtmultimedia-plugin-audio-pulseaudio
Requires:   nemo-qml-plugin-notifications-qt5
Requires:   nemo-qml-plugin-dbus-qt5
Requires:   libkeepalive
Requires:   python3-base >= 3.9
Requires:   python3-libs
Requires:   libjpeg-turbo

%description
Native Qt Quick application with integrated Tamagotchi and Digimon cores.
All firmware and required ROM artwork are supplied by the user.

%prep
%autosetup -n %{name}-%{version}

%build
%qmake5 CONFIG+=sailfish
%make_build
if test -f qml-local-artwork.qrc; then
    %{_libdir}/qt5/bin/rcc -binary qml-local-artwork.qrc -o artwork.rcc
fi

%install
%qmake5_install
if test -f qml-local-artwork.qrc; then
    install -Dm644 artwork.rcc "%{buildroot}%{_datadir}/harbour-tamaemu/artwork.rcc"
fi
%files
%license LICENSE backends/digicolr/LICENSE.unspdefs
%doc README.md THIRD_PARTY_NOTICES.md
%{_bindir}/harbour-tamaemu
%{_datadir}/applications/harbour-tamaemu.desktop
%{_datadir}/icons/hicolor/86x86/apps/harbour-tamaemu.png
%{_datadir}/harbour-tamaemu/
