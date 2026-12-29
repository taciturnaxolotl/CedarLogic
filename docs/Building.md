# Building

Building CedarLogic on Linux and Windows is possible. Doing so on MacOS should be possible.

## Windows

### Required Programs

- [ ] [Visual Studio](https://visualstudio.microsoft.com/downloads/) 2022 with the **Desktop development with C++** workload. The free Build Tools for Visual Studio are enough. Visual Studio Code alone is not.
- [ ] [Git](https://git-scm.com/downloads)
- [ ] [CMake](https://cmake.org/download/)
- [ ] [Task](https://taskfile.dev/installation/), a recent version. Runs the build commands.
- [ ] [GitHub CLI](https://cli.github.com/). Downloads Skia. Sign in once with `gh auth login`.
- [ ] [NSIS](https://nsis.sourceforge.io/Download). Only needed to build the installer.

### Build and Run CedarLogic

1. [Clone](https://docs.github.com/en/repositories/creating-and-managing-repositories/cloning-a-repository) this repo and go into its folder:

   ```powershell
   git clone <repository URL>
   cd CedarLogic
   ```

2. Download Skia, the library CedarLogic draws with. You only need to do this once per clone:

   ```powershell
   gh repo set-default origin
   task skia
   ```

   If you cloned your own fork, use `upstream` instead of `origin`. Skia comes from the main repo's CI builds, which a personal fork usually doesn't have.

3. Build and open CedarLogic. The first build takes a while, because it also builds wxWidgets:

   ```powershell
   task run
   ```

To work in Visual Studio, open `build\release\CedarLogic.sln`.

### Build CedarLogic Installer

After building CedarLogic, run:

```powershell
cmake --build --preset release --target package
```

The installer is created in `build\release`.

## Linux

### Required Programs

- [ ] Your choice of IDE/editor
- [ ] [CMake](https://cmake.org/download/) (probably use the version from your package manager)
- [ ] A C++ compiler.

### Dependencies

#### Debian based distributions

```bash
sudo apt install build-essential cmake git libwxgtk3.2-dev -y
```

Note, if you don't have at least libwxgtk3.2 or later, you can get around this by adding this flag to your cmake build command:
`-DUSE_SYSTEM_WXWIDGETS=0`.

#### Arch

```bash
sudo pacman -S --needed base-devel wxwidgets-gtk3 glu git cmake fontconfig
```

### Skia

Skia is the renderer, so the build requires it. Almost nothing ships a Skia
package, so get the prebuilt dist from CI:

```bash
task skia          # needs the `task` runner and `gh`, authenticated
```

That drops a dist in `build/skia-dist` and prints the path. Without `task`, pass
your own with `-DSKIA_ROOT=<dir>`; a dist is any tree with `include/` and
`lib/`.

On Linux, `USE_SYSTEM_SKIA` defaults to ON, which looks for a pkg-config `skia`
first. If your distro has one, it will be used, but it tracks whatever milestone
the distro tracks and the API drifts. The pinned dist is the supported path:
pass `-DUSE_SYSTEM_SKIA=OFF` to insist on it.

### Build CedarLogic Executable

From within the root of the CedarLogic repo:

```bash
# If you struggled to get a late enough version of wxWidgets, this is the command you add `-DUSE_SYSTEM_WXWIDGETS=0` to.
cmake -B build -DCMAKE_BUILD_TYPE=Release \
    -DUSE_SYSTEM_SKIA=OFF -DSKIA_ROOT="$PWD/build/skia-dist"

cmake --build build -j8
```

There is now a CedarLogic executable in the `build` directory.

If the window comes up with a blank canvas, run it from a terminal: a renderer
that cannot get at the window says so on stderr. That means the GL context or
the Skia build is at fault, not the circuit.

## macOS

### Required Programs

- [ ] Xcode Command Line Tools (`xcode-select --install`)
- [ ] [CMake](https://cmake.org/download/) (or `brew install cmake`)

### Build CedarLogic App Bundle

From within the root of the CedarLogic repo:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

There is now a `CedarLogic.app` in the `build` directory.

### Build DMG Installer

```bash
cd build
cpack -G DragNDrop
```

This creates `CedarLogic-<version>-Darwin.dmg` in the build directory.

### Code Signing (Optional)

For distribution outside the Mac App Store, you need an Apple Developer ID certificate.
To sign the app and DMG:

```bash
# Sign the app bundle (replace with your Developer ID)
codesign --deep --force --verify --verbose \
    --sign "Developer ID Application: Your Name (TEAMID)" \
    --options runtime \
    build/CedarLogic.app

# Create signed DMG
hdiutil create -volname "CedarLogic" -srcfolder build/CedarLogic.app \
    -ov -format UDZO build/CedarLogic-signed.dmg

# Sign the DMG
codesign --force --sign "Developer ID Application: Your Name (TEAMID)" \
    build/CedarLogic-signed.dmg
```

For notarization (required for macOS 10.15+):

```bash
# Submit for notarization
xcrun notarytool submit build/CedarLogic-signed.dmg \
    --apple-id "your@email.com" \
    --team-id "TEAMID" \
    --password "app-specific-password" \
    --wait

# Staple the notarization ticket
xcrun stapler staple build/CedarLogic-signed.dmg
```

For local development/testing without a Developer ID, you can use ad-hoc signing:

```bash
codesign --deep --force --sign - build/CedarLogic.app
```

### Auto-Update Support (Optional)

CedarLogic uses [Sparkle](https://sparkle-project.org/) for automatic updates on macOS and [WinSparkle](https://winsparkle.org/) on Windows. Both verify every download against an EdDSA signature before installing it, and both use the *same* key pair, so one `generate_keys` run covers both platforms.

Each side reads the public key differently: Sparkle takes it from `SUPublicEDKey` in the bundle's Info.plist, while WinSparkle looks for a Windows resource named `EdDSAPub` of type `EDDSA`. Passing `-DSPARKLE_ED_PUBLIC_KEY` at configure time fills in both.

Leave the key out and you get a build with no updater on macOS, and a Windows build whose updater accepts payloads without checking them. WinSparkle needs 0.9.0 or newer for this at all; earlier versions have no EdDSA support and silently install unsigned updates.

**Generate Sparkle keys:**

```bash
# Download Sparkle tools
SPARKLE_VERSION="2.6.4"
mkdir -p ~/.sparkle-tools
cd ~/.sparkle-tools
curl -L "https://github.com/sparkle-project/Sparkle/releases/download/${SPARKLE_VERSION}/Sparkle-${SPARKLE_VERSION}.tar.xz" | tar -xJ

# Generate keys
./bin/generate_keys
```

This outputs your public and private keys. **Save both securely** - you'll need the private key to sign future updates.

**Build with Sparkle key:**

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release \
  -DSPARKLE_ED_PUBLIC_KEY="your-public-key-here"
cmake --build build
```

The public key gets embedded in the app's `Info.plist` and tells the updater how to verify signed updates.

> [!IMPORTANT]
> - Never commit the private key to version control
> - Store the private key securely (you'll need it to sign every update)
> - For CI/GitHub releases, add both keys to GitHub Secrets (see `.github/workflows/release.yml`)

## Developing Notes

It is time-intensive to re-install CedarLogic each time you wish to test a code change, so run the executable straight out of the build tree. It finds the `res/`
folder the build copied next to it, whether that is the build root (a single-config build) or its parent (a multi-config one, like `build/Release`).

The gate library and the toolbar icons are compiled into the executable, so the app starts correctly wherever it is run from. Only the help book is still read
from disk; point at it with the `CEDARLOGIC_RESOURCES_DIR` environment variable if you keep it somewhere else, e.g. `export CEDARLOGIC_RESOURCES_DIR="./build"`.

You can also build many other solutions, which come with cool things like the ability  to unit test portions of the code, and whatnot. We are trying to break the code apart
into multiple libraries that do not share memory to make reasoning about the code and updating it and testing it much easier.

Here is what each solution (in Visual Studio) within the CedarLogic solution does:

- **ALL_BUILD** Does what the name implies, probably builds everything. TODO: verify
- **Catch2** Builds the Catch2 unit test framework which is brought in via CMake's attempt at a module-ish build-time dependency pull system. It's a dependency for unit tests, not something we modify.
- **Catch2WithMain** Another piece of Catch2
- **CedarLogic** This creates a CedarLogic executable in `build/Release` or `/Debug`, whatever you've picked.
- **INSTALL** Attempts to install CedarLogic on your computer.
- **Logic** Builds the new logic core, which is not yet integrated with the rest of CedarLogic
- **PACKAGE** Builds the installer
- **test_logic** Builds the new logic core's unit tests, which run as an executable and report back the result. This uses Catch2. Note, you'll want to run the test_logic executable in a terminal or you'll lose the results in an instant.
- **XMLParser** Is a step towards breaking the XML parsing out into it's own library, with an identifiable interface so we can swap out serialization backends without worrying about what else we broke. There are good reasons to even hope for a day when we don't use XML at all and switch to JSON or YAML.
- **ZERO_CHECK** This may be a null operation. If memory serves rightly, CMake on Windows at least automatically creates all the all-caps build targets, and this may be a target that exists but is useless.

If you want to debug CedarLogic and do so prettily, do a `Debug` type of build, and then look up how to set the Visual Studio settings to run the CedarLogic.exe you built
from the debug button.
