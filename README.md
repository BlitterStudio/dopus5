# Directory Opus 5

[![Build](https://github.com/BlitterStudio/dopus5/actions/workflows/makefile.yml/badge.svg?branch=master)](https://github.com/BlitterStudio/dopus5/actions/workflows/makefile.yml)
[![Latest release](https://img.shields.io/github/v/release/BlitterStudio/dopus5?display_name=tag&sort=semver)](https://github.com/BlitterStudio/dopus5/releases/latest)
[![License: APL 1.1](https://img.shields.io/badge/license-APL%201.1-blue.svg)](COPYING)
[![Issues](https://img.shields.io/github/issues/BlitterStudio/dopus5)](https://github.com/BlitterStudio/dopus5/issues)
[![Last commit](https://img.shields.io/github/last-commit/BlitterStudio/dopus5/master)](https://github.com/BlitterStudio/dopus5/commits/master)

A maintained continuation of **Directory Opus 5 Magellan II** for AmigaOS 3,
AmigaOS 4, MorphOS, and AROS, building on the 2012 APL source release with
GCC / cross-toolchain support, modern platform fixes, and ongoing module
work.

> Looking for the original 2012 APL release notes? See [`README.legacy`](README.legacy).
> The project was historically known as **dopus5allamigas**; the
> repository and project name are now just **dopus5**.

## Table of contents

- [Supported platforms](#supported-platforms)
- [Downloads](#downloads)
  - [Installing](#installing)
- [Building](#building)
  - [Using your own toolchain](#using-your-own-toolchain)
  - [Per-platform make targets](#per-platform-make-targets)
  - [Release archives](#release-archives)
  - [SFTP support](#sftp-support)
  - [xadopus.module](#xadopusmodule)
- [Testing](#testing)
  - [Filetype files](#filetype-files)
  - [MagicWB icon set](#magicwb-icon-set)
- [Project status](#project-status)
- [License and trademarks](#license-and-trademarks)
- [Credits](#credits)
- [Links](#links)

## Supported platforms

| Platform   | Architectures                                            | Notes                                           |
| ---------- | -------------------------------------------------------- | ----------------------------------------------- |
| AmigaOS 3  | m68k 68020-60 (default) and plain m68k 68000             | Tested on OS 3.1, 3.1.4, 3.2 and 3.9            |
| AmigaOS 4  | PPC                                                      |                                                 |
| MorphOS    | PPC                                                      |                                                 |
| AROS       | i386 (ABIv0), x86_64 (ABIv1 and ABIv11), aarch64 (ABIv1) | All AROS targets have CI debug + release parity |

The 68000 OS3 variant ships in its own archive (`DOpus5_<rev>_os3-68000.lha`)
so users on stock 68000-based hardware (A500, A600, A1000, A2000, CDTV) can
run DOpus5 without needing the 020+ build. A1200 / A3000 / A4000 owners
should use the regular `os3` archive, which targets `-m68020-60 -mtune=68030`.

## Downloads

Pre-built binaries for every supported platform are published under
[Releases](https://github.com/BlitterStudio/dopus5/releases). Each tagged
release ships one `DOpus5_<rev>_<platform>.lha` per target.

AROS on x86_64 has two incompatible ABIs. Choose the archive by system:

- `DOpus5_<rev>_x86_64-aros-v1.lha`: native build for [mainline PC snapshots](https://github.com/tomaszstaniak/aros-snapshots/releases)
  (ABIv1). It does not need the Eleven compatibility layer.
- `DOpus5_<rev>_x86_64-aros.lha`: ABIv11 systems.

### Installing

Unpack the archive anywhere, for example to `RAM:`, and double-click
`Install DOpus5`. The script needs the Installer program that comes with
each supported system.

- **New installation:** choose the drawer to install into; the script
  creates a `DOpus5` drawer there.
- **Upgrade:** when the `DOpus5:` assign points to an existing
  installation, the script offers to upgrade it. Quit Directory Opus
  first. The program, libraries, modules, commands, manuals, ARexx
  scripts and stored items are replaced, and the images and icons unless
  you choose to keep them; configuration drawers
  (`Buttons`, `Environment`, `Settings`, `Filetypes`, `Commands`,
  `Desktop`, `Groups`, `Themes`, `Sounds`, `System`) only receive files
  they do not have yet.
- **Images and icons:** the standard set for RTG and other screens with
  many colours, or the 8 colour MagicWB set (MWB_DOpus 8 by Trevor
  Morris and Leo Davidson) for 8 and 16 colour screens, with borderless
  lister toolbar and FTP bank buttons and "Remap icon images" off in new
  installations. Suggested for AmigaOS 3 without RTG; remembered in
  `ENVARC:DOpus5Icons`. An upgrade that changes the set offers to replace
  `Buttons/Toolbar` and `Buttons/FTP_image` (keeping the old ones as
  `.old`). The MagicWB files are also in `IconSets/MagicWB` of the
  archive, laid out like the archive root.
  An upgrade can also keep the files in `Images` and `Icons`, for example
  if you changed them; it then only adds the ones that are missing. The
  answer is remembered in `ENVARC:DOpus5Images`.
- **Start mode:** manually, from an `Opus5_Startup` icon in
  `SYS:WBStartup` when Workbench starts, or (AmigaOS 3) instead of
  Workbench. Workbench replacement makes `DOpus5:C/LoadDB` resident as
  `LoadWB` in `S:User-Startup`, so the Startup-Sequence is not changed;
  hold Shift during boot to get Workbench. The installer remembers the
  choice in `ENVARC:DOpus5Startup`.
- **Optional:** a `;BEGIN DOpus5` block in `S:User-Startup` with the
  `DOpus5:` assign and `Path DOpus5:C ADD` (always written for
  Workbench replacement). Declining it later empties the block.
- **Load dopus5.library at boot (AmigaOS 3):** for the manual and
  Workbench start modes, the block can also run `DOpus5:C/LoadDOpusLib`.
  Opus then shows AppIcons that programs in `SYS:WBStartup` added before
  it started; the library stays in memory until the next reboot.
  Remembered in `ENVARC:DOpus5Preload`.

#### Updating from Opus

"Check for Updates..." in the Opus menu compares the running version with
the readme of the matching Aminet upload (`DOpus5_<platform>`, for every
AROS build `DOpus5_i386-aros`), so a release is offered once it is on Aminet.
Opus can then download the archive for the same build, unpack it with
`xadmaster.library` or `C:LhA` (`C:LhA` if `xadmaster.library` is 12.1,
which changes the file names) and start `Install DOpus5`.

- **GitHub** is offered if there is a TLS library (AmiSSL 6 or newer on
  AmigaOS 3 and 4). Opus verifies the certificate and the SHA-256 of the
  archive.
- **Aminet** works everywhere, also on a 68000, but over plain HTTP, so
  Opus cannot verify the archive. It has no 64-bit AROS builds; there Opus
  shows the release page address.

#### Installing by hand

The archive keeps the program files and the default configuration apart:

- `DOpus5`: the program, `Libs`, `Modules`, `C`, `Help`, `ARexx`, `Icons`,
  `Images`, `Storage` and `WBStartup`.
- `Defaults/DOpus5`: `Buttons`, `Environment`, `Settings`, `Filetypes`,
  `Commands`, `Desktop`, `Groups`, `Themes`, `Sounds`, `System` and the
  icons of `DirectoryOpus` and the `Help` drawer.

Unpack the archive to a place of its own, not over an installation. The
examples use `Work:DOpus5`.

**New installation:** copy both and the drawer icon. Without the second line
Directory Opus lacks the default toolbars, menus and filetypes.

```
Copy DOpus5 Work:DOpus5 ALL CLONE
Copy Defaults/DOpus5 Work:DOpus5 ALL CLONE
Copy DOpus5.info Work: CLONE
```

**Upgrade:** quit Directory Opus and copy `DOpus5` only. Files in the program
drawers are replaced, your configuration is not touched.

```
Copy DOpus5 Work:DOpus5 ALL CLONE
```

To keep your own toolbar images and icons, delete the `Images` and `Icons`
drawers of the unpacked `DOpus5` before you copy it.

New filetypes and other new default files are in `Defaults/DOpus5`; copy the
ones you want. Copying the whole drawer over an installation replaces your
settings with the defaults.

For the MagicWB images and icons, copy `IconSets/MagicWB/DOpus5` over the
installation after the lines above. A new installation also needs
`IconSets/MagicWB/Defaults/DOpus5`, which replaces the lister toolbar, the
FTP bank, both environments and the two icons.

Directory Opus assigns `DOpus5:` to its own drawer when it starts, so no
assign is needed to run it.

FTPS and SFTP on AmigaOS 3 and AmigaOS 4 need
[AmiSSL](https://github.com/jens-maus/amissl/releases) 6 or newer
(`util/libs/AmiSSL-v6-OS3.lha` or `util/libs/AmiSSL-v6-OS4.lha` on
Aminet). With an older AmiSSL only plain FTP connects; FTPS and SFTP
connections report that AmiSSL 6 is needed.

## Building

The project builds with cross-compilation toolchains. The recommended way is
via the prebuilt Docker images used by CI:

| Target              | Docker image                                 |
| ------------------- | -------------------------------------------- |
| AmigaOS 3 (m68k)    | `amigadev/crosstools:m68k-amigaos`           |
| AmigaOS 4 (PPC)     | `amigadev/crosstools:ppc-amigaos`             |
| MorphOS (PPC)       | `amigadev/crosstools:ppc-morphos`             |
| AROS i386 (ABIv0)   | `midwan/aros-compiler:i386-aros`             |
| AROS x86_64 (ABIv11)| `midwan/aros-compiler:x86_64-aros`           |
| AROS x86_64 (ABIv1) | `midwan/aros-compiler:x86_64-aros-v1`        |
| AROS aarch64 (ABIv1)| `midwan/aros-compiler:aarch64-aros`          |

The two x86_64 AROS images both provide `x86_64-aros-gcc`, but their SDKs are
not compatible. Build `x86_64-aros` and `x86_64-aros-v1` each in its own
image; their output goes to separate `bin.<target>` and `.objects/<target>`
directories.

CI builds with the latest image of each tag. Each build job logs the digest
of the image it used under "Pull toolchain images"; run that digest instead of
the tag to reproduce a CI build.

The OS3 builds use GCC 16. Binutils 2.46.0.20260504 relocated the base load
of library-call stubs against the code hunk in LTO links, so a program crashed
on the first call through such a stub; OS3 stayed on GCC 6.5.0b until the
binutils 2.47 build in `amigadev/crosstools:m68k-amigaos`. After an OS3 build,
`make os3 verify-os3-stubs` (or `make os3-68000 verify-os3-stubs`) fails if a
binary has such a stub. CI runs it for both OS3 targets.

The images include the SDKs required by the FTP module: the AmiSSL 6 SDK,
zlib and codesets on OS3; the AmiSSL 6 SDK, zlib and codesets on OS4; and
codesets on MorphOS, whose SDK provides OpenSSL and zlib.

The AROS aarch64 image uses Clang 18 with the large, non-PIC code model and
links through AROS `collect-aros`; the other AROS images use GCC. The makefiles
select the correct compiler, keep Clang objects separate from older GCC
objects, and keep project include directories ahead of the AROS SDK headers.
`make verify-aarch64-aros` builds the program, library and `ftp.module`, checks
that all three contain the absolute relocation sequences required by the AROS
aarch64 loader, and rejects GOT relocations that the loader cannot apply. If you
built with `sftp=no`, pass it to this command too.

Native builds on Amiga / MorphOS / AROS are also possible if you have a
working compiler, libc, and the platform SDK installed.

### Using your own toolchain

Outside the images, the FTP module needs the same SDKs in your cross
toolchain. For OS3 these are:

- the AmiSSL 6 SDK (`AmiSSL-6.x-SDK.lha` from the
  [AmiSSL releases](https://github.com/jens-maus/amissl/releases)): copy
  `AmiSSL/Developer/include/*` into the compiler's include directory
  (`<prefix>/m68k-amigaos/include`) and
  `AmiSSL/Developer/lib/AmigaOS3/libamissl*.a` into
  `<prefix>/m68k-amigaos/lib`;
- the codesets SDK (`codesets-6.x.lha` from the
  [libcodesets releases](https://github.com/jens-maus/libcodesets/releases)):
  copy `codesets/Developer/include/*` into `<prefix>/m68k-amigaos/include`;
- zlib (`zlib.h`, `zconf.h` and `libz.a`) built for m68k-amigaos.

The [AmigaPorts toolchain](https://github.com/AmigaPorts/m68k-amigaos-gcc)
installs all three with `make sdk-amissl sdk-codesets zlib`. Without the
AmiSSL headers the build stops in the bundled libssh2 with
`openssl/opensslconf.h: No such file or directory`.

### Per-platform make targets

From inside the toolchain environment:

```sh
cd source

make os3            # AmigaOS 3 (default: -m68020-60 -mtune=68030)
make os3-68000      # AmigaOS 3, plain 68000 (-m68000)
make os4            # AmigaOS 4 (PPC)
make mos            # MorphOS (PPC)
make i386-aros      # AROS i386 (ABIv0)
make x86_64-aros    # AROS x86_64 (ABIv11)
make x86_64-aros-v1 # AROS x86_64 (ABIv1, mainline on a PC)
make aarch64-aros   # AROS aarch64 (ABIv1, Raspberry Pi 3/4/5 64-bit)
```

By default the build is a debug build. Add `debug=no` for the optimised
release build:

```sh
make os3 debug=no
```

### Release archives

Building the `.lha` archive uses the same makefile:

```sh
cd source
make os3 release debug=no
```

The release archive ends up under `releases/` as
`DOpus5_<rev>_<platform>.lha` (or `..._dev_<platform>_debug.lha` for the debug
variant). It holds the `DOpus5` drawer with the program files, the default
configuration in `Defaults/DOpus5`, the `Install DOpus5` script, the
`IconSets/MagicWB` drawer and `Catalogs/<language>` with the translated
catalogs. Files that users change belong in `Defaults/DOpus5` of
`basedata.lha`, because `DOpus5` is copied over existing installations.
The Polish translations are written in the AmigaPL encoding; the
build also makes an ISO-8859-2 copy of them, packed as
`Catalogs/polski.iso-8859-2`, and the installer asks which one to install.
It suggests AmigaPL where Polish Opus catalogs are already installed and
ISO-8859-2 otherwise, and remembers the choice in `ENVARC:DOpus5Polish`.
`make <platform> release-package` packs an existing build
without compiling again.

The catalogs are compiled from `catalogs/<language>/*.ct` with
[FlexCat](https://github.com/adtools/flexcat) into `catalogs/bin/`
(`make <platform> catalogs`, also run by `release-package`). FlexCat is
only needed when a catalog is missing or older than its `.ct` or `.cd`;
the AROS images do not have it, so compile the catalogs in the os3, os4
or mos image first, as CI does.

### SFTP support

The FTP module supports SFTP via [libssh2](https://libssh2.org/).

- On **AmigaOS 3 / AmigaOS 4 / MorphOS** SFTP is **always built in**:
  the cross-build helper at `source/Modules/ftp/third_party/libssh2/`
  fetches and statically links libssh2 1.11.1 by default.
- On **AROS x86_64 ABIv1** and **AROS aarch64**, `make x86_64-aros-v1` and
  `make aarch64-aros` build SFTP by default. They use the SDK's static libssh2
  and OpenSSL if it has both, as the Docker images do. Otherwise the first
  build downloads and compiles libssh2 1.11.1 and OpenSSL 4.1.1, which needs
  `curl`, `patch`, `perl` and `sha256sum`. Add `SFTP_BACKEND=bundled` to
  always use the downloaded versions, or `sftp=no` to build without SFTP.
- On **AROS i386 / x86_64 ABIv11** SFTP is opt-in and requires a
  toolchain with libssh2:

  ```sh
  cd source
  make i386-aros sftp=yes
  make x86_64-aros sftp=yes
  ```

### xadopus.module

`xadopus.module` (archive-as-folder support via xadmaster.library) is
built by default for every target. The CI Docker images ship the
required `proto/xadmaster.h` headers.

If the headers aren't installed in a local/native build, it fails with
`fatal error: proto/xadmaster.h: No such file or directory`, which
is the expected outcome; install xadmaster's developer headers.

Consult `source/makefile`, `source/makefile.common` and the per-platform /
per-module makefiles for the full list of targets and options.

## Testing

The FTP parser / protocol / TLS tests run on a normal Unix-like host:

```sh
make -C source/Modules/ftp -f makefile.tests test
```

If `libssh2` development headers are installed, the SFTP backend tests can
also be run:

```sh
make -C source/Modules/ftp -f makefile.tests test-libssh2
```

CI runs both of these before kicking off the platform release builds.

The parser of the update check has host tests too:

```sh
make -C source/Modules/updatecheck -f makefile.tests test
```

The checks for the base archive and the installer script need `lha` (or
`7z`) on the path:

```sh
python3 archive/tests/test_basedata_default_drawers.py
```

### Filetype files

`archive/tools/filetype_tool.py` reads the filetype files Directory Opus
keeps in `DOpus5:Filetypes` and `DOpus5:Storage/Filetypes`:

```sh
python3 archive/tools/filetype_tool.py dump  FILE...  # recognition, icon and actions
python3 archive/tools/filetype_tool.py lint  FILE...  # problems to fix before shipping
python3 archive/tools/filetype_tool.py check FILE...  # decode/re-encode round trip
```

`lint` reports a file name that differs from the filetype name, damaged or
partly ignored data, icon paths and commands that need assigns a stock
system lacks, internal commands that neither Opus nor its modules provide
(checked against `source/`, so run it from a checkout), recognition by file
name alone, upper-case datatype IDs and drag'n'drop actions that replace the
default `Copy MOVEWHENSAME` with a plain `Copy`. Use it to review
contributed filetypes before adding them to `basedata.lha`.

### MagicWB icon set

`archive/tools/magicwb_iconset.py` builds `IconSets/MagicWB` of
`basedata.lha` from
[MWB_DOpus8c.lha](https://aminet.net/package/pix/mwb/MWB_DOpus8c) and the
standard files in `basedata.lha`. Run it after changing a default button
bank or an icon the set replaces; it needs LHa for UNIX, so run it in one of
the build images:

```sh
docker run --rm -v "$PWD:/work" -v "$HOME/Downloads:/mwb" \
  amigadev/crosstools:m68k-amigaos \
  sh -c 'cd /work && python3 archive/tools/magicwb_iconset.py /mwb/MWB_DOpus8c.lha /tmp/out --update'
```

The basedata tests fail when the set's banks or environments no longer match
the standard ones, or a default bank uses an image the set lacks.

## Project status

Active development happens here. See:

- [`ChangeLog`](ChangeLog) — full change history (most recent at the top)
- [Releases](https://github.com/BlitterStudio/dopus5/releases) — packaged builds
- [Issues](https://github.com/BlitterStudio/dopus5/issues) — open work and bug reports

Contributions are welcome via pull requests. Please open an issue first if
you're planning a larger change so we can sync on direction.

## License and trademarks

Directory Opus 5 is released under the **AROS Public License (APL) version
1.1** — see [`COPYING`](COPYING).

Optional builds may include or link third-party components. In particular,
the FTP module's SFTP support uses libssh2 and zlib; see
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) for the relevant license
texts.

"Directory Opus" is a registered trademark of GP Software. The APL trademark
licence limits use of the mark to Amiga-like platforms (AmigaOS, MorphOS,
AROS, and compatibles); use on Windows, macOS, Linux, etc. is **not**
permitted.

The release of Directory Opus 5 under the APL does **not** affect the
commercial status of *Directory Opus for Windows*. See
<https://www.gpsoft.com.au> for that product.

## Credits

- **Jonathan Potter / GP Software** — original Directory Opus 5 / Magellan II
  (1993-2012)
- **DOPUS5 Open Source Team** — initial post-APL GCC ports and platform work
  for OS3 / OS4 / MorphOS / AROS (2012-2013)
- **Dimitris Panokostas** ([@midwan](https://github.com/midwan)) — current
  maintainer (2023-present)
- All other contributors listed in [`AUTHORS`](AUTHORS) and the project's
  [contributor graph](https://github.com/BlitterStudio/dopus5/graphs/contributors)

Special thanks to Olaf Schönweiß and the
[power2people.org](https://www.power2people.org) contributors who funded the
original 2012 open-source release.

## Links

- **Issue tracker:** [GitHub Issues](https://github.com/BlitterStudio/dopus5/issues)
- **CI / build status:** [GitHub Actions](https://github.com/BlitterStudio/dopus5/actions/workflows/makefile.yml)
- **Historical project site:** <https://sourceforge.net/p/dopus5allamigas/>
- **Directory Opus for Windows (commercial):** <https://www.gpsoft.com.au>
