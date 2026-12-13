# CoffeeOS

A lightweight Linux for testing servers, with a desktop in the house style of
Sun's own Java desktop and StarOffice/OpenOffice 1.x: Metal's Steel palette,
bold Dialog everywhere, one-pixel bevels on everything, and a Launch menu with
a vertical product stripe down its left edge.

The system is [Void Linux](https://voidlinux.org): runit, no systemd, and
Void's own kernel and packages. The desktop is one C++ program that is the
window manager, the taskbar and eight applications. Apart from five wallpapers,
nothing it draws is an image file: its icons are drawn in code, and the Java
logo is the official vector artwork, carried as path data.

**Version 1.2.0.** The number lives in one place, [`VERSION`](VERSION).

![The CoffeeOS desktop](docs/screenshot.png)

## What is on it

| | |
| --- | --- |
| **Office** | **WordCraft**, **GridCraft** (once called SheetCraft), **DeckCraft** and **PdfCraft** from [ArtCraft](https://github.com/storytold) |
| **Assistants** | **Claude** (Claude Code) and **ChatGPT** (Codex), in a Terminal: `claude` and `codex` |
| **Internet** | **Brave** |
| **Languages** | **Rust** (with Cargo), **Python 3** (with pip), **Java** (OpenJDK 25) and C++ (GCC) |
| **Remote desktop** | **RustDesk** |
| **Servers and networks** | OpenSSH, curl, git, tmux, htop, jq, iperf3, tcpdump, dig, netcat, traceroute, ethtool, strace, lsof |
| **Updates** | Checked against this repository's GitHub releases every time it starts |

Anything else comes from Void's 15,000 packages:
`sudo xbps-install -S nginx`.

## Trying it in VirtualBox

```powershell
.\build.ps1                       # makes out\CoffeeOS-1.2.0-x86_64.iso
.\tools\create-vm.ps1 -Start      # makes a machine with it in the drive, and starts it
```

The live session needs no login. Its user is Java (`java` in a
Terminal), password `coffee`, and nothing it does is kept. To keep things, double-click **Install** on the
desktop. It erases the disk you choose and asks for a user name and
password. The installed system starts on BIOS and UEFI machines alike.

The boot menu also offers a text console without the desktop, and a boot that
copies the CD to memory first.

To stop the machine from outside, choose "Send the shutdown signal" when closing
its window: CoffeeOS takes it as the power button and shuts down properly.

## Updates

When CoffeeOS starts, a service reads the package list in this repository's
`packages` release on GitHub. If it has something newer than what is installed,
the update is downloaded and installed while the splash screen shows the
progress, so the desktop that opens is the new one. Without a network it says
so and carries on; **Esc** skips the wait.

* Packages are signed. xbps, Void's package manager, refuses anything that
  doesn't match the key CoffeeOS ships with ([`packages/keys`](packages/keys)).
* Control Panel, **Updates** turns the check off, or runs one right away. So
  does `coffeeos update` in a Terminal.
* This covers the desktop, the Craft tools, RustDesk, Brave and ChatGPT. Void's
  own packages, the kernel included, are updated with `sudo xbps-install -Su`,
  when you choose.
* **Browsers need frequent security updates.** Brave gets its updates when you
  run `release.ps1`, which packages the newest one, so run it regularly.
* Claude isn't in those packages. `claude install` gives your account its own
  copy, which keeps itself up to date.

To publish an update, raise the number in `VERSION` and run `.\release.ps1`. It
builds, signs and uploads the packages; every CoffeeOS picks them up the next
time it starts. `.\release.ps1 -Iso` also publishes the ISO, once the source it
is made from is committed and pushed. Both make what they upload public, and
need GitHub's `gh` tool, signed in.

The published ISO leaves Claude Code out, because only Anthropic may give it
away; there, the menu entry fetches it from Anthropic the first time. The ISOs
you build for yourself have it on them. `.\build.ps1 -Public` makes the other
kind, in `out\public`.

## The applications

| Application | What it does |
| --- | --- |
| **File Manager** | Folder tree, icons or details, rename, duplicate, properties, and a Wastebasket. |
| **Terminal** | Your shell, with colours, scrollback and mouse support. `coffeeos` lists the commands CoffeeOS adds. |
| **Paint** | Pencil, line, rectangle, ellipse, fill and eraser, sixteen colours, undo. Saves PNG. |
| **Media Player** | Plays WAV, AU, AIFF and MIDI itself, the last through its own small synthesiser. Hands the rest to VLC, if you install it. |
| **Calculator** | Four functions, memory keys, `sqrt`, `1/x`, `%`, LCD-green display. |
| **System Monitor** | Processor load with a graph and a bar per core, memory, hardware, processes, addresses and listening ports. |
| **Mines** | Beginner, intermediate and expert. |
| **Control Panel** | Colour scheme, eleven backdrops, clock, screen lock and updates. |

Documents open in the Craft tools: Word, OpenDocument, RTF and `.txt` files in
WordCraft, spreadsheets and CSV in GridCraft, presentations in DeckCraft and
PDFs in PdfCraft. Any other text, such as logs, settings and code, opens in
`nano`, in a Terminal.

Keyboard: `Ctrl+Alt+T` opens a Terminal, `Ctrl+Esc` the Launch menu,
`Ctrl+Alt+D` minimises everything, `Ctrl+Alt+L` locks the screen,
`Ctrl+Alt+Del` opens the System Monitor, `Alt+Tab` switches windows, `Alt+F4`
closes one, and `F1` shows the About box. `Ctrl+Alt+F1` to `F3` are text
consoles; `Ctrl+Alt+F7` comes back.

## Services

```bash
service                     # what there is, and what is running
sudo service on sshd        # start the SSH server, now and at every start-up
sudo service on rustdesk    # let RustDesk answer while nobody is at the machine
sudo service off sshd
```

SSH and RustDesk's background service are off until you turn them on. The
machine made by `create-vm.ps1` forwards `localhost:2222` to its SSH port:
`ssh -p 2222 java@localhost`.

## Building

On Windows 11, with WSL2, Python and about 15 GB free on the build drive:

```powershell
.\build.ps1                                  # everything
.\build.ps1 -Stage packages,configure,iso    # after changing the desktop or system files
```

The first run makes a small Void Linux distro in WSL, `CoffeeOS-Build`, under
`D:\CoffeeOS-Build` (`-BuildRoot` changes that). Everything is compiled in
there. `wsl --unregister CoffeeOS-Build` removes it. On a Void Linux machine,
run `build/build.sh` as root instead.

The first build also makes the key that signs the packages, in
`%USERPROFILE%\.coffeeos`. **Back it up and keep it private.** Whoever has it
can publish updates that your systems will install, and without it you can't
update them.

```
desktop/        the C++ desktop (CMake)
  src/kit/        the toolkit: X11 windows, layouts, widgets, menus, dialogs, icons
  src/shell/      window manager, taskbar, Launch menu, lock screen, splash, session
  src/apps/       one file per application
  src/media/      PCM decoders, MIDI synthesiser, playback
  src/core/       files, settings       src/sys/   /proc, /sys, the updater's status
  tests/          the checks; the package build runs them
system/         what is laid over Void: services, updater, installer, session scripts
  wallpaper/      the five pictures
packages/       builds CoffeeOS's packages and those of the programs it brings, and signs them
build/          the package list, and the script that makes the image and the ISO
tools/          the build environment and the VirtualBox machine
release.ps1     publishes the packages (and, with -Iso, the ISO) on GitHub
```

Adding an application means writing one file in `desktop/src/apps`, a line in
`apps.h`, one in `main.cpp` and one in `programs.cpp`; the Launch menu, the
taskbar and file associations pick it up from there.

## Limits worth knowing

* The image leaves out firmware for real network cards and graphics, which
  virtual machines don't need: `sudo xbps-install -S linux-firmware-network`.
* While Windows uses its own hypervisor (for WSL 2, Hyper-V or Memory Integrity),
  VirtualBox falls back to a mode that can crash its guests at random, mostly
  as they start. A green turtle in the machine's status bar shows that mode.
  `create-vm.ps1` picks the network card that suffers least, and CoffeeOS
  restarts by itself ten seconds after a kernel crash.
* Without a 3D-capable graphics card the Craft tools draw in software. They
  work, but give the machine two or more processors.

## Licences

CoffeeOS's own code is under the [Apache License 2.0](LICENSE). The image also
holds Void Linux's packages, the Craft tools (Apache-2.0 or MIT), RustDesk
(AGPL-3.0), Brave (MPL-2.0), Codex (Apache-2.0) and OpenJDK (GPL-2.0 with the
Classpath Exception), each under its own licence; the texts are in
`/usr/share/licenses`. Claude Code belongs to Anthropic, under its Commercial
Terms. Java and the Java logo are trademarks of Oracle; Brave, Claude and
ChatGPT are their makers'. None of them has anything to do with CoffeeOS.
