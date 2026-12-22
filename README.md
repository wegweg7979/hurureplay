# hurureplay

![hurureplay showing two drifted payload files](docs/drift.png)

The image builds a config payload into `/usr/share/hurunagus/config`;
`omarchy-hurunagus-configs` replays it into `$HOME`. After a rebase, nothing makes
you remember to run it — and the parts that matter are invisible: a bar layout,
plugin manifests, a theme file. hurureplay answers one question at a glance: **does
`$HOME` still match the image, and what exactly would the replay change?**

One window, keyboard driven, following the Omarchy theme like the other huru apps.

## Sections

The window has three tabs, one job each:

- **Replay** — whether `$HOME` still matches the config payload baked into the
  running image, and the replay that fixes it (unchanged behaviour).
- **Flatpaks** — reads `/usr/share/hurunagus/flatpaks.list` from the image and
  installs only what you tick, `--user`, no polkit prompt. The image used to
  install that list for you at first boot.
- **What's new** — the payload's `changelog.md` next to the real package delta of
  this deployment against the previous one (`rpm-ostree db diff`), so the summary
  and the machine cannot disagree.

`--autostart` shows the window when a replay is due, or once per box when the
image's flatpak list has never been offered.

## How it decides (no timestamps, no guessing)

It runs the image's own tool — `omarchy-hurunagus-configs --plan`, which writes
nothing — and reads the verdict:

| `--plan` line | meaning |
|---|---|
| `identical` | the file in `$HOME` has the payload's bytes |
| `create` | the payload has a file `$HOME` does not |
| `backup` | `$HOME` has a different file; the replay would stash it as `<name>.pre-hurunagus-<stamp>` and write the image's copy |

Any `create` or `backup` line means a replay would change something, so that is
exactly what the banner says. It is right regardless of who ran the command last
— this app, a terminal, or nobody — which a "last ran at" timestamp cannot be.
The booted deployment (`rpm-ostree status --json`) is read alongside for context:
"new image — configs need a replay" versus "configs drifted from the image"
versus "new image — configs already match".

It also names the plugins a replay would **switch off**: the replay writes
`shell.json` whole, and "enabled" *is* a reference in that file, so a plugin that
exists only in `$HOME` loses its slot. Those ids are listed with the
`omarchy plugin enable <id>` line to bring them back.

## Keys

| Key | Action |
|---|---|
| `R` | replay now, with the flags as they are set |
| `P` | rescan the payload |
| `U` | show only files the replay would touch (or all of them) |
| `L` | show/hide the output of the last replay |
| `Q` / `Esc` / `Ctrl+Q` | quit |

The `--no-theme` switch is on the window, not in a man page: it seeds the config
files but leaves your theme and wallpaper alone, where the default replay
re-applies `theme.conf` and advances the wallpaper. `--no-reload` skips asking
the running shell and Hyprland to reload.

## From a shell

```text
hurureplay                      the window
hurureplay --autostart          the window, but only if a replay is needed
hurureplay --check              one line; exit 0 in sync, 1 replay needed, 2 no payload,
                                3 scan failed (timed out or no usable plan)
hurureplay --json               the same verdict as JSON
hurureplay --replay [--no-theme] [--no-reload]
                                run the replay with no window
```

`--check`/`--json` are what an autostart entry, a timer or an agent should use;
neither needs a display. `--json` also carries the changed paths and the plugins
that would be switched off, so a board or a script can act on it. Both are
read-only scans: they report a new image without recording it as seen, so
polling them cannot consume the notice before the window shows it. A scan that
times out or yields no usable plan exits 3 — it is never reported as in sync.

## Being told after a rebase

The binary does not install a trigger of its own; an autostart entry does:

```ini
[Desktop Entry]
Type=Application
Name=huru replay (config check)
Exec=/usr/bin/hurureplay --autostart
Icon=hurureplay
Terminal=false
NoDisplay=true
```

Put it in `/etc/xdg/autostart/` (all users, and systemd's xdg-autostart generator
picks it up — no `enable` step) or `~/.config/autostart/` (one user). The `Exec=`
line must be an absolute path to wherever the binary lives
(`~/.local/bin/hurureplay` for a user install): the generator resolves it against
its own minimal `PATH` and silently skips an entry it cannot find. It scans on
login in well under a second and quits silently when everything matches, so an
image whose payload did not change is not a nag. The scan itself runs headless —
the same code as `--check` — and the window is only started (as a detached
process) once a replay is actually due, so nothing registers a GUI app-id or
loads QML on a login where everything is fine. A rebase requires a reboot, which
is the moment it looks.

For an unattended machine, a user timer works too — `--check` exits 1 exactly when
a replay is due:

```ini
# ~/.config/systemd/user/hurureplay-check.service
[Service]
Type=oneshot
ExecStart=/usr/bin/hurureplay --check
```

## Install

```sh
sudo dnf copr enable wegweg7979/hurureplay
sudo dnf install hurureplay
```

That installs the binary, the launcher entry, the icon and the `/etc/xdg/autostart`
check, so a machine gets the after-rebase prompt with the package.

From source — `bin/build`, then `install -D -m 0755 build/hurureplay ~/.local/bin/`:

```sh
bin/build          # cmake + make, lands in build/hurureplay
bin/test           # offscreen Qt Test run of the parsers
```

A user install needs the autostart entry's `Exec=` pointed at that path; on this
machine it is `~/.config/autostart/hurureplay.desktop` with
`Exec=/var/home/dan/.local/bin/hurureplay --autostart`.

Packaging follows the other huru apps: `rpm/hurureplay.spec` builds from the
GitHub tag, and `pkgbuild/` holds the launcher entry, the autostart entry and the
icon.

## Scope

- It never edits the payload (`/usr` is read-only on these images anyway), never
  deletes a backup, and never runs the replay by itself — `--autostart` only
  offers the window.
- Reading is cheap: one `--plan` run (a bash loop over ~200 files), one
  `rpm-ostree status`, and a walk of only the directories the payload owns — not
  of `$HOME`, which stalls on the rclone FUSE mounts.
- State (`~/.local/state/hurunagus/replay-helper.json`) holds the last seen image,
  the last replay and the switch positions. Writers merge their own fields
  into the file on disk, so concurrent `--check` polls and a window do not
  clobber each other. Deleting it costs one "new image" notice and two
  remembered checkboxes.
