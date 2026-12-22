# hurureplay.spec — says whether the image's config payload still matches $HOME,
# runs omarchy-hurunagus-configs for you, offers the image's flatpak list as a
# pick, and shows what changed between deployments.
#
# hurureplay (https://github.com/wegweg7979/hurureplay, MIT) is a plain C++17
# CMake/Qt6 app, the same shape as hurutube.spec and huruwave.spec in their own
# COPRs: `bin/build` is the build, `pkgbuild/` the launcher entry and icon.
#
# COPR-safe: every dependency is a BuildRequires and the build needs no network.

# The release build produces no debug info, so an empty debuginfo subpackage
# would fail the build.
%global debug_package %{nil}

Name:           hurureplay
Version:        0.1.5
Release:        1%{?dist}
Summary:        Config replay, flatpak pick and what changed, for the running image

License:        MIT
URL:            https://github.com/wegweg7979/hurureplay

Source0:        %{url}/archive/refs/tags/v%{version}/%{name}-%{version}.tar.gz

ExclusiveArch:  x86_64

BuildRequires:  cmake
BuildRequires:  gcc-c++
BuildRequires:  make
BuildRequires:  desktop-file-utils
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtdeclarative-devel

# Runtime: the thing it reads the deployment from, and the Qt modules the window
# needs. rpm-ostree is not linked, it is executed.
#
# The replay command itself is deliberately NOT a Requires: it is image payload,
# not a package — nothing owns /usr/sbin/omarchy-hurunagus-configs (the image's
# build.sh writes it) — so a hard requirement would make this package
# uninstallable on the very image it ships in. A machine without the payload is
# reported by the app itself: "No Hurunagus payload here", exit 2.
Requires:       rpm-ostree
Requires:       qt6-qtbase
Requires:       qt6-qtdeclarative
Requires:       qt6-qtwayland
# The Flatpaks tab shells out to flatpak; the target image ships it, others
# get a page that reports the check could not be made rather than a hard fail.
Suggests:       flatpak

%description
hurureplay compares the config payload baked into the running hurunagus image
with the files in $HOME, using the image's own `omarchy-hurunagus-configs --plan`
so the answer matches what a replay would really do. It shows the files that
would be created or backed up, names the local-only plugins a replay would switch
off, and runs the replay with the --no-theme and --no-reload switches on the
window. A second section offers the image's suggested flatpaks as a --user
pick, and a third shows the image changelog beside the real package delta
between deployments.

`--autostart` opens the window only when a replay is due (or the flatpak list
has never been offered), so an autostart entry tells you after a rebase and
stays quiet otherwise. `--check` and `--json` are the scriptable pair; they
exit 3 when the scan itself fails.

%prep
%autosetup -n %{name}-%{version}

%build
%cmake -DCMAKE_BUILD_TYPE=Release
%cmake_build

%install
install -D -m 0755 %{_vpath_builddir}/hurureplay %{buildroot}%{_bindir}/hurureplay
install -D -m 0644 pkgbuild/hurureplay.svg \
  %{buildroot}%{_datadir}/icons/hicolor/scalable/apps/hurureplay.svg
install -D -m 0644 pkgbuild/hurureplay.desktop \
  %{buildroot}%{_datadir}/applications/hurureplay.desktop
install -D -m 0644 pkgbuild/hurureplay-autostart.desktop \
  %{buildroot}%{_sysconfdir}/xdg/autostart/hurureplay.desktop

%check
desktop-file-validate %{buildroot}%{_datadir}/applications/hurureplay.desktop
desktop-file-validate %{buildroot}%{_sysconfdir}/xdg/autostart/hurureplay.desktop
# Offscreen and display-free: the parsers are what has to be right.
%ctest

%files
%license LICENSE
%doc README.md docs/drift.png
%{_bindir}/hurureplay
%{_datadir}/icons/hicolor/scalable/apps/hurureplay.svg
%{_datadir}/applications/hurureplay.desktop
%config(noreplace) %{_sysconfdir}/xdg/autostart/hurureplay.desktop

%changelog
* Tue Dec 22 2026 wegweg7979 <diode-crumb-0h@icloud.com> - 0.1.5-1
- Scans fail closed: a plan run that crashes or prints no payload files is a
  scan failure (new --check/--json exit 3), never "in sync"; scan timeouts are
  reported instead of exited 0 or hanging --replay for five minutes.
- Headless scans (--check/--json/--autostart) are read-only: they report a new
  image without recording it seen, so the autostart window still announces it.
  State writes merge per-field under a lock instead of overwriting snapshots.
- Live theme following actually follows (the watcher is connected now), the
  rounding poll and the flatpak/delta reads are asynchronous, deployment
  state resets between scans, CLI options are validated, and the flatpak
  offer marker is only consumed when the offer is shown.
* Thu Dec 10 2026 wegweg7979 <diode-crumb-0h@icloud.com> - 0.1.4-1
- Flatpak pick and what's-new sections alongside the replay: install the image's
  suggested flatpaks as a --user selection, and read the payload changelog next
  to the real rpm-ostree db diff of this deployment against the previous one.
* Thu Dec 03 2026 wegweg7979 <diode-crumb-0h@icloud.com> - 0.1.3-1
- Drop the hard Requires on omarchy-hurunagus-configs. The command is image payload
  written by build.sh, so no package provides it, and an image that installs this
  RPM from the COPR would have failed dependency resolution at build time. The app
  already reports a missing payload itself.
* Thu Dec 03 2026 wegweg7979 <diode-crumb-0h@icloud.com> - 0.1.2-1
- The binary reads its version from the spec, so `--version` and the package can no longer disagree (0.1.1 shipped a binary that still said 0.1.0).
* Thu Dec 03 2026 wegweg7979 <diode-crumb-0h@icloud.com> - 0.1.1-1
- The test binary is headless by ctest property (QT_QPA_PLATFORM=offscreen), not by
  whoever runs it. Without that, %check aborted in mock where no platform plugin
  exists, and the first COPR build failed at the last step for a reason that had
  nothing to do with the code.
* Thu Dec 03 2026 wegweg7979 <diode-crumb-0h@icloud.com> - 0.1.0-1
- First release: the payload comparison runs the image's own --plan, so the
  verdict is what a replay would really do rather than a guess from timestamps.
- The window carries --no-theme and --no-reload, lists the files that would be
  created or backed up, and names the local-only plugins a replay would switch
  off (the replay writes shell.json whole).
- --autostart for an autostart entry: scans on login, opens only when a replay is
  due, exits silently otherwise. --check/--json for scripts, --replay for a
  headless run.
