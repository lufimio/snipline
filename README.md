# Snipline

A standalone screenshot, screen-recording, QR and OCR tool for **Hyprland and
niri**, built with C++20 and Qt Quick.

Snipline provides a compact selection toolbar, explicit capture confirmation,
mixed-scale cross-monitor screenshots and a small background service.
The initial release is **v0.1.0**. Licensed under the [MIT License](LICENSE).

## Features

- **Screenshots:** region, monitor and isolated-window targets, with live or
  frozen selection. Move and resize the selection before confirming.
- **Multiple monitors:** cross-monitor screenshot regions, mixed scaling,
  rotated outputs and negative monitor positions. Export uses the highest
  selected monitor density; gaps remain transparent in supported formats.
- **Export and clipboard:** PNG, JPEG and WebP, unique filenames, atomic saves,
  configurable output directories and image copying.
- **Recording:** monitor, single-output region and isolated-window recording;
  countdown, pause/resume, finish and discard; MP4, WebM and silent GIF output.
- **Audio:** select microphone, output or supported application audio from the
  recording toolbar. Application capture never silently substitutes system audio.
- **Encoding:** software codecs and optional hardware encoders, with preflight
  checks and software fallback in automatic mode.
- **Local recognition:** QR/barcode decoding through ZXing-C++ and OCR through
  Tesseract. Successful results are copied without opening a results window.
  QR links open only when explicitly requested.
- **External editors:** independent screenshot/video commands, with filename
  substitution or file contents on stdin. No implicit shell.
- **Uploads:** native libcurl transport, Catbox, Litterbox retention profiles,
  pomf.lain.la and configured custom `.sxcu` definitions.
- **Google Lens:** an explicit image-upload action that opens Lens after a
  successful upload.
- **Desktop integration:** notification actions, configurable shortcuts, JSON
  themes, single-instance CLI control and an optional tray.
- **Recent files:** bounded, memory-only metadata; forgetting entries never
  deletes your captures.

Ordinary captures and configuration changes never upload anything. Upload/Lens
actions run without additional confirmation dialogs. Isolated-window capture
never falls back to a desktop crop.

## Install

### Arch Linux / AUR

Install the **`snipline`** AUR package with your preferred helper:

```sh
paru -S snipline
```

Or:

```sh
yay -S snipline
```

To build the AUR package manually, first install Arch's `base-devel` and `git`,
then review the PKGBUILD before building:

```sh
git clone https://aur.archlinux.org/snipline.git
cd snipline
makepkg -si
```

The package builds a release version with `BUILD_TESTING=OFF`; it does not build,
run or install tests. Optional feature dependencies are listed below.

### Dependencies

Snipline requires a Wayland session with a session D-Bus and compatible native
capture protocols. Use the `hyprctl` or `niri` executable supplied by your compositor.

| Component | Arch packages / requirement |
|---|---|
| C++ runtime | `gcc-libs`, `glibc` |
| Qt UI and Wayland support | `qt6-base` ≥ 6.5, `qt6-declarative`, `qt6-wayland`, `qt6-svg` |
| Monitor-attached overlays | `layer-shell-qt`, `wayland` |
| Native capture | `grim` with the protocols needed by your compositor |
| Recording | `gstreamer` ≥ 1.20, `gst-plugins-base-libs`, `gst-plugins-base`, `gst-plugins-good`, `gst-plugins-ugly`, `gst-libav` |
| Audio client library | `libpulse`; audio capture also needs a running PulseAudio-compatible server, such as PipeWire-Pulse |
| QR/barcode decoding | `zxing-cpp` ≥ 2.0 |
| Upload transport | `curl` / libcurl; **grabit is not required** |

Additional **build dependencies**:

- A C++20 compiler.
- CMake ≥ 3.24, Ninja and pkg-config (`cmake`, `ninja`, `pkgconf`).
- `wayland-protocols` ≥ 1.41 and `hyprland-protocols` ≥ 0.8.
- Wayland's `wayland-scanner` and the development headers for the libraries above.

Optional dependencies:

| Feature | Dependency |
|---|---|
| OCR | `tesseract` and language models, for example `tesseract-data-eng` |
| Screenshot annotation | An editor such as `satty`, configured explicitly |
| Video editing | A configured video editor |
| GIF export | `ffmpeg` |
| Additional/hardware encoders | Appropriate GStreamer plugins, including `gst-plugins-bad` where applicable, GPU drivers and supported hardware |
| Tray icon | A desktop StatusNotifierItem/system-tray host |
| Notification buttons | A notification service with action support |
| Lens / opening links | A configured default browser / desktop URL handler |

Only installed and usable encoders are available. Run `snipline doctor` to inspect
dependencies, advertised capture capabilities and codecs without capturing pixels.

### Build v0.1.0 from source

On Arch, install the required build and runtime dependencies:

```sh
sudo pacman -S --needed base-devel cmake ninja pkgconf \
  qt6-base qt6-declarative qt6-wayland qt6-svg layer-shell-qt \
  wayland wayland-protocols hyprland-protocols grim curl \
  gstreamer gst-plugins-base-libs gst-plugins-base gst-plugins-good \
  gst-plugins-ugly gst-libav libpulse zxing-cpp
```

Download the **`snipline-0.1.0.tar.gz`** source asset from the **v0.1.0** release,
then extract and build it:

```sh
tar -xf snipline-0.1.0.tar.gz
cd snipline-0.1.0

cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr/local \
  -DBUILD_TESTING=OFF
cmake --build build --parallel
sudo cmake --install build
```

The install includes `snipline`, its encoder-probe and recognition helpers,
the desktop launcher, example configuration, default theme and optional
desktop-integration examples. Startup and compositor bindings are **not enabled
or modified automatically**.

You can run `./build/snipline` before installing. If another version is already
resident, run `snipline quit` first so commands reach the newly built binary.

## Usage

```sh
# Screenshots: select first, then confirm
snipline capture region
snipline capture monitor --live
snipline capture window --frozen

# Recording
snipline record region
snipline record pause
snipline record resume
snipline record stop
snipline record status
snipline record discard

# Local recognition
snipline qr region
snipline ocr monitor --frozen
snipline ocr --file "/path/to/image.png"

# Explicit uploads and Lens
snipline upload --file "/path/to/file.png" --service pomf
snipline lens region --live
snipline lens --file "/path/to/image.png"

# Existing saved files, using the numbering from `snipline recent`
snipline upload --recent 1 --service catbox
snipline qr --recent 2
snipline ocr --recent 3
snipline lens --recent 1

# Background service and optional tray
snipline daemon
snipline daemon --tray

# Recent metadata and lifecycle
snipline recent
snipline forget
snipline cancel
snipline quit

# Diagnostics and command help
snipline doctor
snipline help
snipline record --help
```

`recent`, `doctor`, and `record status` show readable, sectioned reports by
default. Terminal output uses color; redirected output, `TERM=dumb`, and
`NO_COLOR` disable it. For scripts, request the original JSON explicitly:

```sh
snipline recent --json
snipline doctor -j
snipline record status -j
```

JSON output contains no styling. D-Bus report methods still return JSON.
Human-readable reports escape terminal control characters in paths and messages.

`upload`, `qr`, `ocr`, and `lens` accept `--recent N` instead of `--file`.
The index is **1-based**, newest first, and refers to the same combined
screenshot/video list shown by `recent`; QR/OCR/Lens require that exact entry
to be an image. Missing, empty, unreadable or unsuitable entries fail rather
than selecting a different file. Upload accepts either images or recordings.
Use `--service` with Upload or `--lens-service` with Lens to override the host.
These commands execute on the saved file without a selector; uploads/Lens are
explicit network actions, while QR/OCR remain local.

Recent history belongs to the running resident, contains at most 32 saves,
and disappears on restart/`forget`. `--recent` never scans output directories
or starts a resident to reconstruct history. It cannot be combined with
`--file`, a target, live/frozen timing, or capture-setting overrides.

Live selection is the default. **Enter or Space** confirms; **Escape** cancels
selection. The arrow menu offers save/copy/open/editor/upload actions as
applicable. Opening, editing, uploading and Lens do not also produce a redundant
saved-file notification.

### Direct actions and CLI overrides

Common flags have short forms: `-n/--no-ui`, `-o/--output <file>`,
`-l/--live`, `-f/--frozen`, and `-c/--cursor`. Other settings are long-only.

```sh
# Drag a region using only the minimal picker; execute on mouse release
snipline capture region -n -l -c -o "$HOME/Pictures/selection.png"

# No selector: coordinates are global logical pixels, including negative origins
snipline capture -n -c --region="-1200,100,800,600" -o "$HOME/Pictures/region.webp"
snipline capture -n --monitor DP-1 -o "$HOME/Pictures/monitor.png"

# Exact isolated window: address, capture identifier, or unique app ID
snipline capture -n --window 0x12345678 -o "$HOME/Pictures/window.png"

# Hidden recording; use record pause/resume/stop/discard to control it
snipline record -n -c --monitor DP-1 --countdown 0 --fps 60 \
  --video-format webm --codec vp9 -o "$HOME/Videos/session.webm"

# Explicit result actions: no extra upload confirmation
snipline capture region -n --action upload --service catbox
snipline ocr -n --region="100,100 640x480" --ocr-languages eng
```

Without `-n`, these flags preselect/configure the normal toolbar and still
require confirmation. With `-n`, a complete region/window target or a monitor
executes without showing a selector. An unspecified region/window shows only
the selection overlay: drag-release or window-pick executes, Escape cancels.
Monitor capture defaults to the first compositor output unless `--monitor`
names one. A window value matches an exact capture ID/identifier, Hyprland
address, or app ID; ambiguous matches fail instead of choosing another source.
Hyprland addresses/app IDs can be inspected with `hyprctl -j clients`.

`-o` is an **output file**, not a monitor. Its extension selects the image/video
format unless explicitly overridden. Parent directories are created, but an
existing output is never overwritten. Cursor pixels must lie inside the chosen
region/window; frozen screenshots retain the pointer position at snapshot time.

Per-request settings also include:

| Settings | Flags |
|---|---|
| Target and timing | `--region`, `--window`, `--monitor`, `--live`, `--frozen` |
| Saving | `--directory`, `--format`, `--filename-template`, `--clipboard`, `--no-clipboard` |
| Completion | `--action capture\|save\|copy\|open\|folder\|edit\|upload`, `--editor`, `--notifications`, `--no-notifications` |
| Video | `--video-format`, `--codec`, `--encoder`, `--fps`, `--countdown`, `--max-duration` |
| Audio | `--system-audio`, `--microphone`, their `--no-…` counterparts, `--system-audio-device`, `--microphone-device`, repeatable `--audio-source` |
| OCR and uploads | `--ocr-languages`, `--service`, `--lens-service` |

Options are command-specific; use `<command> --help`. QR/OCR reject cursor
capture; recordings reject frozen timing and copy-only output. Explicit audio
source IDs must exist in the current source catalog; unavailable sources fail
without substitution. Audio device/source overrides remain session-only, not
JSON audio configuration. Target/action overrides cannot be combined with
`--file`.

Overrides are sent to the resident and restored after the action; they do not
rewrite configuration. Commands remain asynchronous: a forwarded command's
success means the request was accepted, not that encoding/upload has finished.

Recording pause/resume commands both toggle the current pause state. Discard
deletes the unfinished recording; finish publishes the saved recording.
`snipline cancel` also cancels uploads and can discard an active recording.

The process stays resident for clipboard ownership and notification actions.
Further invocations forward commands to it. Restart it to change startup options,
configuration, theme or tray mode. Per-request CLI options do not require a restart.
Closing/hiding recording controls does not pause
recording; visible controls may appear in the recorded content.

Repeated selections reuse hidden per-output windows and QML trees when the
layout is unchanged. Session state and captured images are cleared on close.
UI-only live scene graphs stay warm; sessions that displayed frozen images
release scene-graph resources rather than retaining screenshot textures.
The resident also prebuilds hidden UI after an initial metadata-only output
query. This does not show a selector, capture pixels or poll the desktop.
On Hyprland, output discovery uses the local IPC socket when available, with
`hyprctl` as a compatibility fallback; capture still revalidates the layout.
The first opening before warmup finishes can still cost more, and frozen selection must acquire new
background frames before showing its UI. Use `--live` when immediate selection
over the desktop is preferred.

### Default shortcuts

| Action | Shortcut |
|---|---|
| Capture / Record / QR / OCR / Lens | Ctrl+1 / Ctrl+2 / Ctrl+3 / Ctrl+4 / Ctrl+5 |
| Region / Monitor / Window | Shift+1 / Shift+2 / Shift+3 |
| Toggle live/frozen selection | Ctrl+L |
| Confirm / cancel selection | Enter or Space / Escape |
| Save / copy | Ctrl+S / Ctrl+C |
| Open / open folder | Ctrl+O / Ctrl+Shift+O |
| Annotate or edit / upload | Ctrl+E / Ctrl+U |

Actions are available only where applicable. Shortcuts can be overridden in JSON.

Enable **Show cursor** in the toolbar (or press `Ctrl+Shift+C`) to include the
compositor's cursor in screenshots or recordings, including isolated windows.
It defaults off for each new selection; screenshot and recording preferences
are separate within a selection. Changing it in frozen mode acquires a fresh
snapshot, preserving the selected region. QR/OCR always exclude the cursor.
See [desktop binding examples](packaging/bindings.md) for optional compositor-level
bindings and login startup.

## Configuration

Notifications support per-event enablement, button lists, timeouts, urgency,
replacement and content visibility. Existing boolean settings still work;
see [notification configuration](docs/notifications.md) for the schema, examples
and event list.

The shipped `config.example.json` includes all notification event sections with
their current defaults and a `$schema` reference to
[`config.schema.json`](config.schema.json) for editor completion and validation.
Both files are installed under `share/snipline`. For offline editing, point
`$schema` to the installed schema file (for example,
`/usr/share/snipline/config.schema.json`, or `/usr/local/share/snipline/config.schema.json`
for a default source install). Snipline treats `$schema` as metadata and never
downloads it; an editor may fetch the online schema.

The optional configuration file is:

```text
~/.config/snipline/config.json
```

`$XDG_CONFIG_HOME` is respected. Use `--config /path/to/config.json` for an
alternative file. Defaults work without creating a configuration file.

Start with [`config.example.json`](config.example.json), also installed under
`<prefix>/share/snipline/`. For an AUR installation this is
`/usr/share/snipline/config.example.json`.

Minimal example:

```json
{
  "clipboard": true,
  "notifications": true,
  "notificationTimeout": 5000,
  "screenshots": {
    "directory": "~/Pictures/Snipline",
    "live": true,
    "format": "png",
    "editor": ""
  },
  "recording": {
    "directory": "~/Videos/Snipline",
    "format": "mp4",
    "codec": "auto",
    "encoder": "auto",
    "fps": 30
  },
  "uploaders": {
    "default": "catbox",
    "timeout": 180,
    "custom": []
  },
  "lens": {
    "destination": "litterbox-1h"
  }
}
```

Audio sources are selected in the recording toolbar, not JSON. There is no
session-settings panel; regular capture/recording options remain in the toolbar.
Data-only JSON themes can be selected with `--theme /path/to/theme.json`; the
default tokens are in [`themes/default.json`](themes/default.json).

### Editors

Set `screenshots.editor` and/or `recording.editor`, for example:

```json
{
  "screenshots": { "editor": "satty --filename -" },
  "recording": { "editor": "losslesscut {}" }
}
```

`{}` is replaced with the saved filename after argument parsing, preserving
spaces in filenames. Without `{}`, the file's **contents** are connected to stdin;
no filename is appended. No shell is invoked. An unconfigured editor is disabled
in-app and omitted from notification actions.

Editors control their own output paths. Snipline does not infer a successful edit
from an editor closing, and an editor given a filename can modify that original.

### Uploads and Lens

Built-in destination IDs:

- `catbox`
- `litterbox-1h`, `litterbox-12h`, `litterbox-24h`, `litterbox-72h`
- `pomf` — pomf.lain.la

Add trusted local `.sxcu` paths to `uploaders.custom`, then select them using
`sxcu:Name`, where `Name` is the definition's name. Relative paths resolve against
the configuration directory; `~/` is supported.

The supported subset is POST/PUT multipart requests with a fixed HTTPS endpoint,
`FileFormName`, literal string `Arguments`, string `Headers`, and a URL template
of `{response}` or a JSON path such as `{json:files[0].url}`. HTTP is allowed only
for loopback endpoints. Definitions are limited to 64 KiB; treat authentication
headers as credentials. Redirects and automatic host fallback are not used.

Uploads retain the original file. Success copies the URL and offers **Open only**
in the completion notification. Ordinary uploads do not launch a browser.
Failures include curl/HTTP details and expire after the configured notification
timeout, or five seconds if that setting is zero.

Lens uploads an image to its configured host, then opens Google Lens with the
public image URL. This sends data to both services; Google's retention is
independent of the intermediate host. Lens does not replace the clipboard.
Cancellation cannot remove data already accepted remotely.

## v0.1.0 limitations

- Native capture requires compatible compositor protocols; **portal fallback is
  not implemented**. Unsupported isolated capture fails without substituting
  another source.
- Cross-monitor screenshots are supported; **cross-monitor recording is not**.
- Real Hyprland/niri mixed-DPI, window-isolation and recording certification
  remains incomplete. Automated/offscreen tests are not proof of every desktop
  combination.
- Public upload availability is not guaranteed. Catbox and Litterbox have
  returned empty responses or HTTP 403/412, including `Invalid uploader`.
  Lens cannot proceed if its intermediate upload fails.
- Recent metadata is limited to 32 deduplicated successful saves and is
  memory-only. It is hidden while locked and forgotten on restart.

See the [compatibility notes](docs/compatibility.md) and
[manual acceptance checklist](docs/manual-testing.md).

## Development and testing

### Optional startup timing logs

Timing diagnostics are compiled out of normal builds. To include them:

```sh
cmake -S . -B build -DSNIPLINE_ENABLE_TIMING_LOGS=ON
cmake --build build --parallel
```

They remain quiet unless `SNIPLINE_TRACE_STARTUP=1` is set at runtime. Restart
the resident with the newly built binary and that environment variable, then
invoke a capture from another terminal with the same variable:

```sh
./build/snipline quit
SNIPLINE_TRACE_STARTUP=1 ./build/snipline daemon
```

```sh
SNIPLINE_TRACE_STARTUP=1 ./build/snipline capture region --live
```

The client reports its forwarding time. The daemon reports native-helper
start/finish times, output preparation, QML setup/construction, window exposure,
scene-graph initialization and first-frame submission. Render milestones are
timestamped on the render thread, not when a queued GUI-thread log is processed.
These are diagnostic timings, not proof of when a compositor displays a frame.
Frozen selection must acquire its backgrounds first and can take longer than
live selection. Logs contain timings/output names, not screenshot contents.

Disable the instrumentation again with `-DSNIPLINE_ENABLE_TIMING_LOGS=OFF`.

To build and run automated tests separately from the release build:

```sh
cmake -S . -B build-tests -G Ninja -DBUILD_TESTING=ON
cmake --build build-tests --parallel
ctest --test-dir build-tests --output-on-failure
```

Optional JSON Schema checks use Python's `jsonschema` package:
`python tests/config_schema_test.py`. This is a development-only dependency,
not a runtime or package-build requirement.

Some integration tests additionally use Python, FFmpeg, D-Bus utilities and a
private PulseAudio server. Public-host upload tests require explicit opt-in;
normal regression tests do not upload desktop captures.

For release archives, checksummed PKGBUILDs and GitHub workflows, see
[`packaging/README.md`](packaging/README.md).
