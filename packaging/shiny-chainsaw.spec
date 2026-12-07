Name:           shiny-chainsaw
Version:        0.2.2
Release:        1%{?dist}
Summary:        Lightweight Markdown viewer for technical docs

License:        MIT
URL:            https://github.com/Fate1099/shiny-chainsaw
Source0:        %{name}-%{version}.tar.xz

BuildRequires:  gcc
BuildRequires:  desktop-file-utils
BuildRequires:  meson >= 0.63
BuildRequires:  ninja-build
BuildRequires:  pkgconfig(glib-2.0)
BuildRequires:  pkgconfig(gtk+-3.0) >= 3.24
BuildRequires:  pkgconfig(libsoup-3.0)
BuildRequires:  pkgconfig(libgvc)
BuildRequires:  pkgconfig(libcgraph)
BuildRequires:  pkgconfig(librsvg-2.0)

Requires:       gtk3 >= 3.24
Requires:       glib2

# The project was named md-viewer until the 0.2.0 rename; obsolete the old
# package so upgrades replace it instead of leaving both installed.
Obsoletes:      md-viewer < %{version}
Provides:       md-viewer = %{version}

%description
Shiny Chainsaw is a pure, lightweight Markdown viewer written in C with GTK3.
It has no runtime dependency on external Markdown renderers; the parser is
implemented in-repo in C.

%prep
%autosetup

%build
%meson
%meson_build

%install
%meson_install
desktop-file-validate %{buildroot}%{_datadir}/applications/io.github.Fate1099.shiny-chainsaw.desktop

%check
meson test -C %{_vpath_builddir} %{_smp_mflags} --print-errorlogs

%post
update-desktop-database %{_datadir}/applications &> /dev/null || :
gtk-update-icon-cache -f -t %{_datadir}/icons/hicolor &> /dev/null || :
glib-compile-schemas %{_datadir}/glib-2.0/schemas &> /dev/null || :

%postun
update-desktop-database %{_datadir}/applications &> /dev/null || :
gtk-update-icon-cache -f -t %{_datadir}/icons/hicolor &> /dev/null || :
glib-compile-schemas %{_datadir}/glib-2.0/schemas &> /dev/null || :

%files
%license LICENSE
%doc README.md CHANGELOG.md
%{_bindir}/shiny-chainsaw
%{_datadir}/applications/io.github.Fate1099.shiny-chainsaw.desktop
%{_datadir}/icons/hicolor/scalable/apps/io.github.Fate1099.shiny-chainsaw.svg
%{_datadir}/glib-2.0/schemas/io.github.Fate1099.shiny-chainsaw.gschema.xml
%{_mandir}/man1/shiny-chainsaw.1*

%changelog
* Sun Dec 06 2026 jimipohlers <jimipohlers@outlook.de> - 0.2.2-1
- Use a read-only arrow cursor, show a hand over links, and make document
  links clickable.

* Sun Dec 06 2026 jimipohlers <jimipohlers@outlook.de> - 0.2.1-1
- Keep the hanging indent on continued and wrapped list lines.

* Sun Dec 06 2026 jimipohlers <jimipohlers@outlook.de> - 0.2.0-1
- Markdown Extra, local Graphviz and Pikchr diagrams, adaptive tables and
  images, search highlighting, sidebar ellipsis and GNOME integration fixes.

* Sun Dec 06 2026 jimipohlers <jimipohlers@outlook.de> - 0.1.0-5
- Ellipsize long sidebar outline entries.
- Highlight all search matches and the current match.

* Sun Dec 06 2026 jimipohlers <jimipohlers@outlook.de> - 0.1.0-4
- Paint zebra stripes on the table cell containers so they are visible.

* Sun Dec 06 2026 jimipohlers <jimipohlers@outlook.de> - 0.1.0-3
- Add theme-aware zebra striping to table rows.

* Sun Dec 06 2026 jimipohlers <jimipohlers@outlook.de> - 0.1.0-2
- Markdown Extra support, adaptive table/image rendering, and local
  Graphviz/Pikchr diagrams.
- Fix the desktop icon, startup notification class, and dark-theme following.

* Fri Oct 23 2026 jimipohlers <jimipohlers@outlook.de> - 0.1.0-1
- First packaged release: CommonMark and GFM rendering, live reload,
  recent-file list, image loading via libsoup.