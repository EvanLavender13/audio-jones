# LED Output

Add an output path that streams the final rendered frame to an LED display over WiFi. Each frame is center-cropped to the LED grid's aspect, downsampled through a chain of half-size render textures, read back to the CPU, gamma-corrected, and sent as DDP packets over UDP. A new "LED" panel holds the settings and previews the outgoing frame. Settings persist in a new app-level settings file, independent of presets. A PC-side receiver script lets the whole path be verified before any hardware exists. Firmware is out of scope for this plan.

**Research**: `docs/research/led_output.md`

## Design

### Types

`src/config/led_output_config.h`:

```cpp
#define LED_OUTPUT_HOST_MAX 64
#define LED_OUTPUT_SIZE_MIN 1
#define LED_OUTPUT_SIZE_MAX 128
#define LED_OUTPUT_DEFAULT_PORT 4048

struct LedOutputConfig {
  bool enabled = false;
  char host[LED_OUTPUT_HOST_MAX] = ""; // IPv4 dotted-quad of the receiver
  int port = LED_OUTPUT_DEFAULT_PORT;  // UDP port (1-65535)
  int width = 16;                      // LED columns (1-128)
  int height = 16;                     // LED rows (1-128)
  float brightness = 1.0f;             // Output scale (0.0-1.0)
  float gamma = 2.2f;                  // LED gamma curve (1.0-3.0)
};
```

No `LED_OUTPUT_CONFIG_FIELDS` macro: `host` is a char array, so serialization is manual (same reason `ColorConfig` and `Playlist` are manual).

<!-- Implementation note: the header also defines LED_OUTPUT_PORT_MIN/MAX, LED_OUTPUT_BRIGHTNESS_MIN/MAX and LED_OUTPUT_GAMMA_MIN/MAX, and inline LedOutputClampInt and LedOutputConfigClamp (needing math.h), shared by settings load, the LED panel (which clamps the whole config each frame) and the output module. -->

`src/config/app_settings.h`:

```cpp
#define APP_SETTINGS_PATH "audiojones_settings.json"

struct AppSettings {
  LedOutputConfig ledOutput;
};

bool AppSettingsLoad(AppSettings *settings, const char *filepath);
bool AppSettingsSave(const AppSettings *settings, const char *filepath);
```

`src/output/udp_sender.h` (plain C types only, includes nothing but `<stdbool.h>`):

```cpp
typedef struct UdpSender UdpSender;

UdpSender *UdpSenderInit(void);
void UdpSenderUninit(UdpSender *sender);
bool UdpSenderSetTarget(UdpSender *sender, const char *host, int port);
bool UdpSenderSendDdpFrame(UdpSender *sender, const unsigned char *rgb,
                           int byteCount);
```

`src/output/led_output.h` (includes `raylib.h`, `<stdbool.h>`; forward-declares `struct LedOutputConfig`):

```cpp
typedef enum {
  LED_OUTPUT_STATUS_DISABLED,
  LED_OUTPUT_STATUS_NO_TARGET,    // enabled, host empty or not a valid IPv4
  LED_OUTPUT_STATUS_SENDING,
  LED_OUTPUT_STATUS_SOCKET_ERROR, // socket unavailable or last send failed
} LedOutputStatus;

typedef struct LedOutput LedOutput;

LedOutput *LedOutputInit(const LedOutputConfig *config);
void LedOutputUninit(LedOutput *led);
void LedOutputProcess(LedOutput *led, const Texture2D &finalFrame);
LedOutputStatus LedOutputGetStatus(const LedOutput *led);
Texture2D LedOutputGetPreview(const LedOutput *led);
```

`LedOutput` (opaque, defined in `led_output.cpp`):

```cpp
#define LED_CHAIN_MAX 16

struct LedOutput {
  const LedOutputConfig *config; // owned by AppContext, outlives this struct
  UdpSender *sender;             // NULL when the socket could not be opened
  RenderTexture2D chain[LED_CHAIN_MAX];
  int chainCount;
  RenderTexture2D target;        // ledWidth x ledHeight
  Texture2D preview;             // R8G8B8, the bytes as sent; id 0 until first frame
  int srcWidth;                  // sizes the chain was built for
  int srcHeight;
  int ledWidth;
  int ledHeight;
  unsigned char frameBytes[LED_OUTPUT_SIZE_MAX * LED_OUTPUT_SIZE_MAX * 3];
  unsigned char lut[256];
  float lutGamma;                // values the LUT was built from
  float lutBrightness;
  char targetHost[LED_OUTPUT_HOST_MAX]; // last host/port given to the sender
  int targetPort;
  bool targetValid;
  LedOutputStatus status;
};
```

`UdpSender` (opaque, defined in `udp_sender.cpp`): the socket handle, the resolved IPv4 destination address, and a `hasTarget` flag.

### Algorithm

#### Per-frame flow (`LedOutputProcess`)

Called once per rendered frame with the final post-gamma texture.

1. If `config->enabled` is false: set status `LED_OUTPUT_STATUS_DISABLED` and return. No GPU work, no readback, no send.
2. Clamp working width and height to `[LED_OUTPUT_SIZE_MIN, LED_OUTPUT_SIZE_MAX]`. If the source texture size or the LED size differs from the cached `srcWidth/srcHeight/ledWidth/ledHeight`, rebuild the chain, the target and the preview texture. This covers window resize and size-slider changes with no explicit resize call.
3. Draw the downsample chain (below).
4. Read the target texture back with `LoadImageFromTexture`, pack into `frameBytes` (below), then `UnloadImage`.
5. Upload `frameBytes` to the preview texture with `UpdateTexture`.
6. If `config->host` or `config->port` differs from `targetHost/targetPort`: copy them and call `UdpSenderSetTarget`, storing the result in `targetValid`.
7. Status and send:
   - `sender == NULL`: `LED_OUTPUT_STATUS_SOCKET_ERROR`
   - `!targetValid`: `LED_OUTPUT_STATUS_NO_TARGET`
   - otherwise call `UdpSenderSendDdpFrame(sender, frameBytes, ledWidth * ledHeight * 3)`; `LED_OUTPUT_STATUS_SENDING` on true, `LED_OUTPUT_STATUS_SOCKET_ERROR` on false

Steps 2-5 run whenever output is enabled, even with no valid target, so the preview works without hardware.

#### Center crop

The source is cropped to the LED grid's aspect ratio, centered:

```
cropW = min(srcW, floor(srcH * ledW / ledH))
cropH = min(srcH, floor(srcW * ledH / ledW))
cropX = (srcW - cropW) / 2
cropY = (srcH - cropH) / 2
```

For a 1920x1080 window and a 16x16 grid this is the centered 1080x1080 square.

#### Downsample chain

Build rule, starting from the crop size:

```
w = cropW, h = cropH
while (w / 2 > ledW && h / 2 > ledH && chainCount < LED_CHAIN_MAX):
    w = w / 2, h = h / 2
    chain[chainCount++] = LoadRenderTexture(w, h)
target = LoadRenderTexture(ledW, ledH)
```

For 1080 to 16 the levels are 540, 270, 135, 67, 33, then the target at 16. For 1080 to 64 the levels are 540, 270, 135, 67, then the target at 64.

- Every chain level gets `SetTextureFilter(TEXTURE_FILTER_BILINEAR)` and `SetTextureWrap(TEXTURE_WRAP_CLAMP)`. `LoadRenderTexture` defaults to point filtering, and each level is sampled when drawing the next. A bilinear half-size draw is an exact 2x2 box average.
- Chain and target textures are standard 8-bit RGBA from `LoadRenderTexture`.
- Draw order: source crop rect into `chain[0]`, each level into the next, last level into `target`. With zero levels the crop rect draws straight into `target`.
- Every draw is `BeginTextureMode(dest)`, `DrawTexturePro` covering the whole destination, `EndTextureMode`. The source rectangle uses a negative height, the same convention as `RenderUtilsDrawFullscreenQuad`, so orientation is preserved from level to level. The first draw's source rect is `{cropX, cropY, cropW, -cropH}`; later draws use the full source level.
- Rebuild unloads all existing chain levels, the target and the preview before creating new ones. `LedOutputUninit` unloads the same set.

<!-- Implementation note: the research doc says the final frame can exceed 1.0 and the first chain draw clamps it. shaders/gamma.fs already normalizes to [0,1] and writes alpha 1.0, so the frame reaching the chain is in range and opaque; default alpha blending is safe for every chain draw. -->

#### Readback and packing

<!-- Implementation note: readback uses rlReadTexturePixels + MemFree because LoadImageFromTexture logs at INFO on every call; the data layout is identical (8-bit RGBA, bottom row first). -->

`LoadImageFromTexture(target.texture)` returns 8-bit RGBA with the bottom row first. Pack into `frameBytes` as row-major from the top-left, 3 bytes per pixel, R then G then B:

```
for y in 0..ledH-1:
    srcRow = ledH - 1 - y
    for x in 0..ledW-1:
        frameBytes[(y * ledW + x) * 3 + c] = lut[rgba[(srcRow * ledW + x) * 4 + c]]   for c in 0..2
```

#### LED gamma and brightness

A 256-entry lookup table, rebuilt only when `config->gamma` or `config->brightness` differs from `lutGamma/lutBrightness`:

```
lut[v] = round(255 * brightness * pow(v / 255, gamma))
```

Brightness is clamped to `[0, 1]` and gamma to `[1, 3]` before use. This is separate from the pipeline's display gamma shader, which is unchanged.

#### Preview texture

<!-- Intentional deviation: the research doc says the preview draws the target-size texture, but its own check requires the preview to show gamma and brightness, which that texture never has. The preview shows the bytes as sent, and readback runs on every enabled frame so it works with no target. -->

<!-- Implementation note: the preview and scripts/ddp_receiver.py show the sent bytes through an inverse monitor gamma (1/2.2), so they simulate how linear LEDs will look instead of appearing double-gamma dark on a monitor. The bytes sent are unchanged; the script's --raw flag shows them unmodified. -->

A `Texture2D` in `PIXELFORMAT_UNCOMPRESSED_R8G8B8`, `ledW x ledH`, created with `LoadTextureFromImage` from `frameBytes` and set to `TEXTURE_FILTER_POINT`. It holds exactly the bytes sent, so it shows orientation, gamma and brightness as the LEDs receive them. Because it is uploaded top row first, it displays upright with standard UVs.

#### DDP packetization (`UdpSenderSendDdpFrame`)

File-local constants in `udp_sender.cpp`:

```cpp
#define DDP_HEADER_LEN 10
#define DDP_MAX_DATA 1440 // 480 pixels
#define DDP_FLAGS_VER1 0x40
#define DDP_FLAGS_PUSH 0x01
#define DDP_TYPE_RGB24 0x0B
#define DDP_ID_DISPLAY 1
```

The frame is split into consecutive chunks of at most `DDP_MAX_DATA` bytes. Each packet is a 10-byte header followed by its chunk:

| Byte | Field | Value |
|---|---|---|
| 0 | flags | `DDP_FLAGS_VER1`; last packet of the frame: `DDP_FLAGS_VER1 \| DDP_FLAGS_PUSH` |
| 1 | sequenceNum | `0` (unused; receivers skip sequence checks) |
| 2 | dataType | `DDP_TYPE_RGB24` |
| 3 | destination | `DDP_ID_DISPLAY` |
| 4-7 | channelOffset | byte offset of this chunk within the frame, big-endian |
| 8-9 | dataLen | chunk length in bytes, big-endian |

No timecode. A 16x16 frame (768 bytes) is one packet with push set. A 64x64 frame (12,288 bytes) is nine packets, eight of 1440 bytes and one of 768, with push on the ninth.

Returns false when there is no target or a send fails. A would-block result is a dropped frame, not an error, and returns true.

#### Socket handling (`udp_sender.cpp`)

- Windows sockets: `WSAStartup` (version 2.2), a UDP `socket`, non-blocking mode via `ioctlsocket`, `sendto`, `closesocket`, `WSACleanup`.
- `UdpSenderSetTarget` parses `host` with `inet_pton(AF_INET, ...)`. IPv4 literals only, no name lookup, so typing in the address field never blocks. Returns false for an empty or invalid address or a port outside 1-65535.
- `UdpSenderInit` returns NULL if startup or socket creation fails.
- This file must not include `raylib.h` or any project header other than `udp_sender.h`; the Windows socket headers and raylib define conflicting names. Define `WIN32_LEAN_AND_MEAN` and `NOMINMAX` before `<winsock2.h>` and `<ws2tcpip.h>`. It cannot call `TraceLog`; `led_output.cpp` logs a warning when `UdpSenderInit` returns NULL.

#### Init policy (`LedOutputInit`)

Returns NULL only on allocation failure. A failed `UdpSenderInit` leaves `sender` NULL and is not fatal: the preview still works and the status reads socket error. No GPU resources are created until the first enabled `LedOutputProcess` call.

#### Pipeline tap

`RenderPipelineExecute` and `RenderPipelineApplyOutput` each gain a trailing `LedOutput *ledOutput` parameter (nullable). In `RenderPipelineApplyOutput`, immediately after the gamma `RenderPass` and before `RenderUtilsDrawFullscreenQuad`:

```
if ledOutput != NULL: LedOutputProcess(ledOutput, pe->pingPong[writeIdx].texture)
```

The call sits inside `ZONE_OUTPUT`, so its cost shows in the existing Output profiler zone. Output continues when the UI is hidden.

#### Settings file

- `AppSettingsLoad`: opens the file, parses JSON, reads the `ledOutput` object. Starts from `AppSettings{}`; a missing file, parse failure or missing key leaves defaults and returns false. After reading, clamps `port`, `width`, `height`, `brightness` and `gamma` to their ranges (width and height drive texture allocation). `host` is read as a string and copied into the char array with truncation, as `playlist.cpp` does.
- `AppSettingsSave`: writes `{"ledOutput": {enabled, host, port, width, height, brightness, gamma}}` with 2-space indent. Same try/catch and stream pattern as `PresetSave`.
- Loaded once at startup. Saved whenever the LED panel reports a committed change.
- Preset load and save do not touch these settings.

#### LED panel (`ImGuiDrawLedPanel`)

Signature: `bool ImGuiDrawLedPanel(LedOutputConfig *cfg, const LedOutput *led)`. Returns true on any frame where a setting was committed: the checkbox toggled, or `ImGui::IsItemDeactivatedAfterEdit()` on any other control.

Window title `"LED"`. Sections use `ImGui::SeparatorText`, never collapsible, in this order:

1. **Target**: `Checkbox("Enabled")`, `InputText("Address")`, `InputInt("Port")` clamped to 1-65535, then a status line in `Theme::TEXT_SECONDARY`: `"Disabled"`, `"No valid address"`, `"Sending"` or `"Socket error"` from `LedOutputGetStatus`.
2. **Geometry**: `SliderInt("Width")`, `SliderInt("Height")`, both `LED_OUTPUT_SIZE_MIN` to `LED_OUTPUT_SIZE_MAX`.
3. **Color**: `SliderFloat("Brightness")` 0.0-1.0 `"%.2f"`, `SliderFloat("Gamma")` 1.0-3.0 `"%.2f"`.
4. **Preview**: the texture from `LedOutputGetPreview` drawn with `rlImGuiImageSize`, width equal to the available content width and height scaled by `height / width` of the grid. When the texture id is 0, a `Theme::TEXT_SECONDARY` line reading `"Enable output to preview"`.

### Parameters

| Parameter | Type | Range | Default | Modulatable | UI Label |
|-----------|------|-------|---------|-------------|----------|
| enabled | bool | - | false | No | Enabled |
| host | char[64] | IPv4 address | "" | No | Address |
| port | int | 1-65535 | 4048 | No | Port |
| width | int | 1-128 | 16 | No | Width |
| height | int | 1-128 | 16 | No | Height |
| brightness | float | 0.0-1.0 | 1.0 | No | Brightness |
| gamma | float | 1.0-3.0 | 2.2 | No | Gamma |

Frames are sent on every rendered frame; there is no rate setting.

### Constants

- Window title: `"LED"`
- Settings file: `APP_SETTINGS_PATH` = `"audiojones_settings.json"` (working directory, gitignored)
- DDP port: `LED_OUTPUT_DEFAULT_PORT` = 4048
- Size limits: `LED_OUTPUT_SIZE_MIN` = 1, `LED_OUTPUT_SIZE_MAX` = 128
- Chain depth limit: `LED_CHAIN_MAX` = 16
- New source directory: `src/output/`

---

## Tasks

### Wave 1: Headers, build and test tooling

#### Task 1.1: LED output config header

**Files**: `src/config/led_output_config.h` (create)
**Creates**: `LedOutputConfig` and the `LED_OUTPUT_*` constants

**Do**: Define the struct and constants exactly as in Design > Types. Include guard, `<stdbool.h>`, no other includes. Inline range comments on each field per conventions.

**Verify**: `cmake.exe --build build` compiles.

#### Task 1.2: App settings header

**Files**: `src/config/app_settings.h` (create)
**Creates**: `AppSettings`, `APP_SETTINGS_PATH`, `AppSettingsLoad`/`AppSettingsSave` declarations

**Do**: As in Design > Types. Includes `config/led_output_config.h` and `<stdbool.h>`. One-line comment per function.

**Verify**: Compiles.

#### Task 1.3: UDP sender header

**Files**: `src/output/udp_sender.h` (create)
**Creates**: `UdpSender` opaque type and its four functions

**Do**: As in Design > Types. Plain C types only; the only include is `<stdbool.h>`. It must stay free of raylib and Windows headers. One-line comment per function.

**Verify**: Compiles.

#### Task 1.4: LED output header

**Files**: `src/output/led_output.h` (create)
**Creates**: `LedOutputStatus`, `LedOutput` opaque type and its five functions

**Do**: As in Design > Types. Includes `raylib.h` and `<stdbool.h>`; forward-declares `struct LedOutputConfig`. Top-of-file comment and one-line comment per function.

**Verify**: Compiles.

#### Task 1.5: Build and project files

**Files**: `CMakeLists.txt` (modify), `.gitignore` (modify), `audiojones_layout.ini` (modify)

**Do**:
- `CMakeLists.txt`: add `file(GLOB OUTPUT_SOURCES CONFIGURE_DEPENDS "src/output/*.cpp")` with the other source globs, add `${OUTPUT_SOURCES}` to `add_executable`, and add `ws2_32` to `target_link_libraries(AudioJones ...)`.
- `.gitignore`: add `audiojones_settings.json`.
- `audiojones_layout.ini`: add a `[Window][LED]` block matching the other docked windows (`Pos=5,6`, `Size=626,774`, `Collapsed=0`) with `DockId=0x00000002,7`, so the panel opens as a tab beside Buses.

**Verify**: `cmake.exe -G Ninja -B build -S . -DCMAKE_BUILD_TYPE=Release` configures and `cmake.exe --build build` compiles.

#### Task 1.6: DDP receiver test script

**Files**: `scripts/ddp_receiver.py` (create)
**Creates**: A PC-side stand-in for the LED hardware

**Do**: Python 3, standard library only (`socket`, `struct`, `argparse`, `tkinter`). Arguments: `--port` (default 4048), `--width` (16), `--height` (16), `--scale` (24). Binds a non-blocking UDP socket on all interfaces, polled from the tkinter event loop, draining every pending packet each tick. Per packet: require at least 10 bytes and version bits `flags & 0xC0 == 0x40`; read offset (big-endian u32, bytes 4-7) and length (big-endian u16, bytes 8-9); reject packets whose length field exceeds the bytes present or whose offset + length exceeds `width * height * 3`; copy data into the frame buffer at the offset. On a packet with the push bit (`0x01`), draw the buffer as row-major RGB from the top-left into a `PhotoImage` scaled by `--scale`, showing the bytes as received with no gamma change. Once per second print frames per second, packets per frame and the rejected-packet count. Must be run with Windows Python (`python.exe scripts/ddp_receiver.py`), not from WSL, so it shares localhost with AudioJones.

**Verify**: `python.exe scripts/ddp_receiver.py --help` runs; the window opens with no sender present.

---

### Wave 2: Implementations

#### Task 2.1: UDP sender

**Files**: `src/output/udp_sender.cpp` (create)
**Depends on**: Wave 1 complete

**Do**: Implement Design > Algorithm > "DDP packetization" and "Socket handling". Follow the include restriction exactly: only `udp_sender.h`, the two Windows socket headers and C standard headers. Use `static_cast`/`reinterpret_cast`, braces on all bodies, `const` on non-reassigned locals.

**Verify**: Compiles and links.

#### Task 2.2: LED output module

**Files**: `src/output/led_output.cpp` (create)
**Depends on**: Wave 1 complete

**Do**: Implement Design > Algorithm > "Per-frame flow", "Center crop", "Downsample chain", "Readback and packing", "LED gamma and brightness", "Preview texture" and "Init policy". Define the `LedOutput` struct from Design > Types. Split into file-local `static` helpers (chain rebuild, chain draw, pack, LUT build, target sync) to keep functions under 50 lines. Includes `led_output.h`, `config/led_output_config.h`, `output/udp_sender.h`, `raylib.h`, `<math.h>`, `<stdlib.h>`, `<string.h>`. Log only on init failure, never per frame.

**Verify**: Compiles and links.

#### Task 2.3: App settings load and save

**Files**: `src/config/app_settings.cpp` (create)
**Depends on**: Wave 1 complete

**Do**: Implement Design > Algorithm > "Settings file". Manual `to_json`/`from_json` for `LedOutputConfig` (the `host` char array rules out the NLOHMANN macro); `from_json` starts with `c = LedOutputConfig{};`. Follow `PresetSave`/`PresetLoad` in `src/config/preset.cpp` for the stream and try/catch shape and `src/config/playlist.cpp` for char-array string handling.

**Verify**: Compiles and links.

#### Task 2.4: LED panel

**Files**: `src/ui/imgui_led.cpp` (create), `src/ui/imgui_panels.h` (modify)
**Depends on**: Wave 1 complete

**Do**: Implement Design > Algorithm > "LED panel". In `imgui_panels.h` add forward declarations `struct LedOutputConfig;` and `typedef struct LedOutput LedOutput;` and the `ImGuiDrawLedPanel` declaration with the other panel functions. Follow `src/ui/imgui_bus.cpp` for panel structure (`Begin`, early-out, `SeparatorText` sections, `End`). Signal Stack rules apply: no `TextColored` section headers, no collapsible sections, no `Separator` + `Spacing` breaks. Includes `config/led_output_config.h`, `output/led_output.h`, `imgui.h`, `rlImGui.h`, `ui/imgui_panels.h`, `ui/theme.h`.

**Verify**: Compiles and links.

---

### Wave 3: Integration

#### Task 3.1: Pipeline tap

**Files**: `src/render/render_pipeline.h` (modify), `src/render/render_pipeline.cpp` (modify)
**Depends on**: Wave 2 complete

**Do**: Implement Design > Algorithm > "Pipeline tap". Forward-declare `typedef struct LedOutput LedOutput;` in the header; include `output/led_output.h` in the `.cpp`. `RenderPipelineExecute` forwards its new parameter to `RenderPipelineApplyOutput`.

**Verify**: Compiles together with Task 3.2 (the signature change breaks the build until `main.cpp` is updated).

#### Task 3.2: Main loop wiring

**Files**: `src/main.cpp` (modify)
**Depends on**: Wave 2 complete

**Do**:
- Include `config/app_settings.h` and `output/led_output.h`.
- `AppContext`: add `AppSettings settings;` and `LedOutput *ledOutput;`.
- `AppContextInit`: assign `ctx->settings = AppSettings{};` (the context is `calloc`ed, so defaults must be assigned explicitly, as the drawable and LFO configs are), call `AppSettingsLoad(&ctx->settings, APP_SETTINGS_PATH)` ignoring the result, then `INIT_OR_FAIL(ctx->ledOutput, LedOutputInit(&ctx->settings.ledOutput));`.
- `AppContextUninit`: call `LedOutputUninit` when the pointer is non-NULL.
- Pass `ctx->ledOutput` as the new last argument to `RenderPipelineExecute`.
- In the UI block, after `ImGuiDrawBusPanel`: call `ImGuiDrawLedPanel(&ctx->settings.ledOutput, ctx->ledOutput)` and, when it returns true, `AppSettingsSave(&ctx->settings, APP_SETTINGS_PATH)`.

**Verify**: `cmake.exe --build build` compiles with no warnings; the app launches with LED output disabled and the LED tab present.

---

## Final Verification

- [ ] Build succeeds with no warnings
- [ ] The LED panel appears as a docked tab
- [ ] Enabled with an empty address: preview appears, status reads "No valid address", no crash
- [ ] Preview is upright and not mirrored compared with the main window, and shows the centered square of the frame
- [ ] `python.exe scripts/ddp_receiver.py` running, address `127.0.0.1`: receiver window matches the panel preview and reports 1 packet per frame at about 60 fps
- [ ] Width and height set to 64, receiver started with `--width 64 --height 64`: image matches, 9 packets per frame, no rejected packets
- [ ] Brightness and Gamma sliders change both the preview and the receiver image
- [ ] Settings survive a restart; loading a preset does not change them
- [ ] Resizing the window keeps output working
- [ ] Output zone time in Analysis > Profiler compared with LED output on and off
- [ ] Flip through presets with the preview on and note which stay readable at 16x16
- [ ] `audiojones_settings.json` does not show in `git status`
