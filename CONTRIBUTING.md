# Contributing to Directory Opus 5

Thanks for your interest in helping out — patches, bug reports, ports and
documentation improvements are all welcome.

This document covers the practical bits: where to discuss work, how to build
and test, and what we expect from a pull request.

## Before you start

For anything bigger than a small fix or typo, **please open an issue first**
so we can sync on direction. Some areas of the codebase have non-obvious
constraints (e.g. byte-order portability for AROS x86_64, OS3 stack budgets,
the 5.90-era IFF schema migration in `config_open.c`) that are easier to
flag up front than to chase down in code review.

- 🐛 Bugs: <https://github.com/BlitterStudio/dopus5/issues>
- 💬 Design / "is this a good idea" questions: open a `Task` issue or use
  the project's [Discussions](https://github.com/BlitterStudio/dopus5/discussions)
- 🔍 Looking for something to work on: search the issue tracker for `good
  first issue` or check `local-notes` items mentioned in the ChangeLog.

## Building

The build system is GCC + GNU make, cross-compiled from a Unix-like host.
The recommended path is the prebuilt Docker toolchains used by CI. CI builds
with the latest image of each tag below; to reproduce a CI build, use the
digest its job logged in the "Pull toolchain images" step of
[the build workflow](.github/workflows/makefile.yml).

| Target              | Docker image                                 |
| ------------------- | -------------------------------------------- |
| AmigaOS 3 (m68k)    | `amigadev/crosstools:m68k-amigaos`           |
| AmigaOS 4 (PPC)     | `amigadev/crosstools:ppc-amigaos`             |
| MorphOS (PPC)       | `amigadev/crosstools:ppc-morphos`             |
| AROS i386 (ABIv0)   | `midwan/aros-compiler:i386-aros`             |
| AROS x86_64 (ABIv11)| `midwan/aros-compiler:x86_64-aros`           |
| AROS x86_64 (ABIv1) | `midwan/aros-compiler:x86_64-aros-v1`        |
| AROS aarch64 (ABIv1)| `midwan/aros-compiler:aarch64-aros`          |

A typical build looks like:

```sh
docker run --rm -v "$PWD":/work amigadev/crosstools:m68k-amigaos \
    sh -c "cd /work/source && make os3 clean && make os3 all"
```

Available platform targets are `os3`, `os3-68000`, `os4`, `mos`,
`i386-aros`, `x86_64-aros`, `x86_64-aros-v1`, and `aarch64-aros`. Add
`debug=no` for an optimised release build, or `release` to also produce the
`.lha` archive in `releases/`. The two x86_64 AROS targets use the same
compiler name with incompatible SDKs, so build each in its own image.

The full reference (including `release-package`, the SFTP build flow and
native-Amiga builds) is in [`README.md`](README.md).

## Testing

If you touched anything in `source/Modules/ftp/`, run the host-side parser
/ protocol / TLS tests before pushing:

```sh
make -C source/Modules/ftp -f makefile.tests test
```

If you have `libssh2` development headers installed locally, also run:

```sh
make -C source/Modules/ftp -f makefile.tests test-libssh2
```

CI runs both of these before the platform builds, so a green CI run is
a good sanity check, but iterating locally is much faster.

If you touched the base archive (`archive/basedata.lha`) or the
installer script, run the checks for both; they need `lha` (or `7z`) on
the path:

```sh
python3 archive/tests/test_basedata_default_drawers.py
```

New or changed filetypes should pass
`python3 archive/tools/filetype_tool.py lint FILE...` before they go into
`basedata.lha`. After changing a default button bank or an icon that the
MagicWB set replaces, rebuild `IconSets/MagicWB` with
`archive/tools/magicwb_iconset.py`. [`README.md`](README.md#testing) has
the details for both tools.

For program / library / module changes, do at minimum a clean OS3 build
and check that no new warnings appeared in the area you touched. CI
covers the full matrix on PR.

## Code style

- Follow the surrounding style of whichever file you're editing. The
  codebase uses tabs for indentation and Allman-ish braces, but the
  exact dialect varies a bit between files inherited from the original
  GP Software / DOPUS5 Open Source Team trees.
- Don't reformat code you're not actually changing — drive-by reformats
  make reviews much harder and pollute `git blame`.
- Don't add new compiler warnings. If GCC starts complaining about your
  changes on any platform, the warning needs to go away before the PR
  can land.
- Keep large buffers off the stack. Opus starts most of its processes,
  listers included, with `STACK_DEFAULT` from `source/Include/dopus/stack.h`
  (8 KB on OS3), and the OS3 build warns about any function whose stack
  frame is larger than 4 KB (`-Wframe-larger-than=4096`, passed to the
  linker too because LTO lays out frames at link time). Allocate such
  buffers instead.
- Avoid dragging in new third-party dependencies casually. Open an issue
  first to discuss the trade-off (especially given the OS3 binary size
  budget and the AROS-x86_64 cross-compiler quirks).

## Pull request expectations

- One logical change per PR. Keep the diff focused and easy to review.
- Reference the issue you're addressing in the PR body (e.g. "Resolves
  #42").
- Add a `ChangeLog` entry at the top of the file in the existing format:

  ```
  [dopus5 next] <short headline>
  <which binaries or archives change>; version bump deferred.

  - bullet describing what changed and (briefly) why
  ```

  The second line names what changes ("Program change", "configopus.module
  change", "Release archive change", "Build-system change; no existing
  program, library, module or command version changes", ...). The release
  process does the version bumps, renames the `next` entries to the
  release version and adds a `[dopus5 <version>] Release summary` above
  them; see the `[dopus5 5.103]` entries for an example.
- Update `documents/DOpus5.guide` if your change affects user-facing
  behaviour and bump its `@$VER` line.
- Bump the relevant `*_REVISION` constant in
  `source/Include/dopus/version.h` if your change affects the program,
  library / modules, or the small command binaries (DOpusRT5 / LoadDB /
  LoadDOpusLib / ViewFont). The release process consolidates revision numbers, so
  individual PRs only need to bump them when they actually touch
  versioned binary surfaces.
- CI (GitHub Actions) must be green before merge. The matrix builds all
  platforms in both debug and release configurations, plus runs the FTP
  tests; flaky failures should be flagged in the PR.

## Branch naming

Anything reasonably descriptive is fine — most of the existing branches
follow `feature/...`, `fix/...`, `docs/...`, `chore/...` prefixes, but
that's a convention rather than a hard rule.

(Note for AI-assistant users: please **don't** prefix branch names with
the assistant's name — keep the branch name about the change itself.)

## License

By submitting a PR you confirm that your contribution is provided under
the [AROS Public License v1.1](COPYING) (the project licence) and that
you have the right to license it under those terms.
