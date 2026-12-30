# 构建终听（zhongting）

## Requirements

构建终听至少需要：

- CMake (3.18+)
- a C++ compiler with C++23 support

The following libraries are required:

* [Qt6](https://www.qt.io) (6.4+, 6.8+ on Windows)
* [TagLib](https://taglib.org) (1.12+)
* [FFmpeg](https://ffmpeg.org) (4.4+)
* [ICU](https://icu.unicode.org/)
* [zlib](https://zlib.net/)
* [libarchive](https://www.libarchive.org/)

At least one of the following is required for audio output:

* [ALSA](https://alsa-project.org)
* [JACK](https://jackaudio.org)
* [PipeWire](https://pipewire.org)
* [PulseAudio](https://www.freedesktop.org/wiki/Software/PulseAudio/)
* [SDL2](https://www.libsdl.org)

The following libraries are optional:
* [KDSingleApplication](https://github.com/KDAB/KDSingleApplication) - will use 3rd party dep if not present on system
* [QCoro](https://github.com/qcoro/qcoro) - will use 3rd party dep if not present on system
* [QtKeychain](https://github.com/frankosterfeld/qtkeychain) - will use 3rd party dep if not present on system
* [libsndfile](https://libsndfile.github.io/libsndfile) - for the sndfile audio input plugin
* [libFLAC](https://xiph.org/flac/) - for the FLAC audio input plugin
* [libmpg123](https://www.mpg123.org/) - for the MPEG audio input plugin
* [libopusfile](https://opus-codec.org/) - for the Opus audio input plugin
* [libvorbis](https://xiph.org/vorbis/) - for the Vorbis audio input plugin
* [OpenMPT](https://lib.openmpt.org/libopenmpt) - for the OpenMPT audio input plugin
* [Game Music Emu](https://github.com/libgme/game-music-emu) - for the GME audio input plugin
* [libebur128](https://github.com/jiixyj/libebur128) - for the ReplayGain scanner plugin
* [libcdio](https://www.gnu.org/software/libcdio/) and libcdio-paranoia - for the Audio CD plugin
* [cdrdao](https://cdrdao.sourceforge.net/) (runtime dependency) - the default writer for audio CD recording and CD-RW erasing
* [libburn](https://dev.lovelyhq.com/libburnia/libburn) (1.2.0+) - an alternative writer for recording and CD-RW erasing
* [SoundTouch](https://www.surina.net/soundtouch/) - for the SoundTouch DSP plugin
* [SoXR (libsoxr)](https://sourceforge.net/projects/soxr/) - for the SoX resampler DSP plugin
* [projectM](https://github.com/projectM-visualizer/projectm) (4.x) - for the projectM visualisation plugin
* libX11, libX11-xcb and libxcb - for X11 global shortcut support

Platform-specific requirements are listed below.

### Debian/Ubuntu

```
sudo apt update
sudo apt install \
    g++ git cmake pkg-config ninja-build libglu1-mesa-dev libxkbcommon-dev zlib1g-dev \
    libx11-dev libx11-xcb-dev libxcb1-dev libasound2-dev libtag1-dev libicu-dev libpipewire-0.3-dev libpulse-dev \
    qt6-base-dev libqt6sql6-sqlite libqt6svg6-dev qt6-tools-dev qt6-tools-dev-tools qt6-l10n-tools \
    qtkeychain-qt6-dev libavcodec-dev libavfilter-dev libavformat-dev libavutil-dev libswresample-dev \
    libflac-dev libmpg123-dev libopusfile-dev libvorbis-dev libsndfile1-dev libopenmpt-dev libgme-dev libarchive-dev \
    libebur128-dev libcdio-dev libcdio-paranoia-dev libsoundtouch-dev libsoxr-dev
```

### Arch Linux

```
sudo pacman -Syu
sudo pacman -S --needed \
    gcc git cmake pkgconf ninja alsa-lib pipewire libpulse icu zlib ffmpeg \
    qt6-base qt6-svg qt6-imageformats qt6-tools qtkeychain-qt6 kdsingleapplication \
    taglib flac mpg123 opusfile libvorbis libsndfile libopenmpt libgme libarchive libebur128 libcdio libcdio-paranoia soundtouch libsoxr
```

### Fedora

```
sudo dnf update
sudo dnf install \
    cmake ninja-build glib2-devel libxkbcommon-x11-devel libxkbcommon-devel zlib-ng-compat-devel \
    alsa-lib-devel qt6-qtbase-devel qt6-qtsvg-devel qt6-qttools-devel qtkeychain-qt6-devel \
    libavcodec-free-devel libavfilter-free-devel libavformat-free-devel libavutil-free-devel libswresample-free-devel \
    taglib-devel kdsingleapplication-qt6-devel libicu-devel pipewire-devel pulseaudio-libs-devel \
    flac-devel mpg123-devel opusfile-devel libvorbis-devel libsndfile-devel libopenmpt-devel game-music-emu-devel libarchive-devel libebur128-devel libcdio-devel \
    libcdio-paranoia-devel soundtouch-devel soxr-devel
```

### Windows

Windows 下构建终听请使用 MSVC。

Install the following tools:

* [Visual Studio 2026](https://visualstudio.microsoft.com/vs/) with the **Desktop development with C++** workload,
  which includes vcpkg
* [Git](https://git-scm.com/download/win)
* [Qt 6](https://www.qt.io/download-qt-installer-oss) using the Qt Online Installer

Qt must be installed separately rather than through vcpkg. In the Qt installer, select an MSVC build of Qt 6.8 or
newer that matches the architecture being built.

Set the following user or system environment variable:

| Variable | Example value |
|----------|---------------|
| `QT_ROOT_DIR` | `C:\Qt\6.8.3\msvc2022_64` |

`QT_ROOT_DIR` must point to Qt's compiler-specific directory, not the top-level `C:\Qt` directory.

## Building

### Building from the command line

1. 打开终端，切换到准备存放终听源码的目录
2. 克隆终听仓库（含子模块）：

```
git clone --recurse-submodules https://github.com/youshiyouzhong/zhongting.git
```

3. 进入目录：`cd zhongting`
4. Run CMake to generate a build environment:

```
cmake -S . -G Ninja -B <BUILD_DIRECTORY>
```

5. 然后构建终听：

```
cmake --build <BUILD_DIRECTORY>
```

* Optionally add `-j$(nproc)` to build faster

A *Release* build is built by default. This can be changed by passing either 
`Debug`, `RelWithDebInfo`, or `MinSizeRel` to `-DCMAKE_BUILD_TYPE`

The following options can be passed to CMake to customise the build:

* `-DBUILD_SHARED_LIBS` - 以共享库形式构建终听的库（默认 ON）
* `-DBUILD_TESTING` - Build tests (OFF by default)
* `-DBUILD_SENSITIVE_TESTING` - Build time-sensitive tests (OFF by default; may be unreliable in heavily 
loaded environments)
* `-DBUILD_PLUGINS` - 构建终听自带的插件（默认 ON）
* `-DPLUGIN_SELECTION` - Select bundled plugins to build. Leave empty for the default set, use `none` for no plugins, 
or use a semicolon/comma-separated list of plugin names to include or `-name` entries to exclude
* `-DBUILD_ALSA` - Build the ALSA plugin (ON by default)
* `-DENABLE_LIBBURN` - Link the Audio CD plugin to libburn when available (ON by default).
  Set this to OFF for a cdrdao-only build. Playback and ripping work without either writer.
* `-DBUILD_TRANSLATIONS` - Build translation files (ON by default)
* `-DBUILD_CCACHE` - Build using CCache if found (ON by default)
* `-DBUILD_PCH` - Build with precompiled header support (OFF by default)
* `-DBUILD_WERROR` - Build with -Werror (OFF by default)
* `-DBUILD_ASAN` - Enable AddressSanitizer (OFF by default)
* `-DINSTALL_FHS` - Install in Linux distros /usr hierarchy (ON by default)
* `-DINSTALL_HEADERS` - Install development files (OFF by default)

### Building with Visual Studio on Windows

Open the repository folder in Visual Studio. Visual Studio will detect `CMakePresets.json`; use the CMake preset
selector to choose one of the vcpkg presets appropriate for the desired architecture and build type:

* `debug-vcpkg` or `release-vcpkg` for x64
* `debug-vcpkg-arm64` or `release-vcpkg-arm64` for ARM64

Visual Studio uses the selected preset to configure the project and vcpkg to install the non-Qt dependencies. Once
configuration has completed, select **Build All** from the **Build** menu.

### Additional plugin directories

启动终听前设置 `FOOYIN_PLUGIN_PATH` 环境变量，可额外搜索插件目录。
Separate multiple directories with `:` on Linux and macOS, or `;` on Windows. These directories are searched in
addition to the default plugin directories.

For example, on Linux:

```sh
FOOYIN_PLUGIN_PATH="/path/to/plugins:/path/to/more/plugins" zhongting
```

## Installing

构建完成后可用以下命令安装终听：

```
cmake --install <BUILD_DIRECTORY>
```

默认安装到 `/usr/local`。
To install to a custom location, either pass it to `-DCMAKE_INSTALL_PREFIX`, or 
use the prefix switch:

```
cmake --install <BUILD_DIRECTORY> --prefix <INSTALL_DIRECTORY>
```

## Uninstalling

卸载终听只需向 CMake 传入 uninstall 目标：

```
cmake --build <BUILD_DIRECTORY> --target uninstall
```

### Notes for package maintainers

* 上述安装脚本会按 Linux FHS 惯例安装终听所需的全部文件。
For non-standard installations outside of this hierarchy, turn off `INSTALL_FHS`.
