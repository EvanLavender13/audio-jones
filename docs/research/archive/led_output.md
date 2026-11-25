# LED Output

AudioJones streams its final rendered frame to physical LED displays over WiFi. The PC keeps doing all rendering; each frame is downsampled to the display's resolution, read back from the GPU, gamma-corrected, and sent as raw RGB bytes over UDP to an ESP32, which only displays what it receives. Stage 1 targets a 16x16 WS2812B matrix (256 pixels). Stage 2 targets a 64x64 HUB75 panel (4,096 pixels). The project doubles as an embedded programming learning path: the first receiver is WLED (no code), then hand-written firmware, then a hand-written LED driver.

## Classification

- **Category**: General (new output path + separate firmware project)
- **Pipeline Position**: Taps the final frame after the gamma pass in `RenderPipelineApplyOutput`. Adds no stage to the visual chain and does not alter the on-screen image.

## References

- `src/render/render_pipeline.cpp:324-330` - end of the output chain; the final frame sits in `pe->pingPong[writeIdx]` after the gamma pass
- `src/render/post_effect.cpp:165-167` - `pingPong[0..1]` are created by `RenderUtilsInitTextureHDR` (32-bit float RGBA, falls back to standard)
- `src/main.cpp:28` (`AppContext`), `src/main.cpp:361-373` (panel draw calls) - lifecycle and UI wiring points
- `CMakeLists.txt:103` - `target_link_libraries(AudioJones ...)`; no socket library is linked today
- [WLED DDP docs](https://kno.wled.ge/interfaces/ddp/) - WLED listens for DDP on UDP port 4048 and ignores the optional timecode
- [WLED e131.cpp](https://raw.githubusercontent.com/wled/WLED/main/wled00/e131.cpp) - `handleDDPPacket`, the receiver behavior the sender must satisfy
- [WLED ESPAsyncE131.h](https://raw.githubusercontent.com/wled/WLED/main/wled00/src/dependencies/e131/ESPAsyncE131.h) - DDP header struct and flag/type constants
- [DDP specification](http://www.3waylabs.com/ddp/) - the protocol's own spec. Unreachable on 2026-11-25; the wire format below comes from WLED's source instead
- [ESP32-HUB75-MatrixPanel-DMA](https://github.com/mrcodetastic/ESP32-HUB75-MatrixPanel-DMA) - HUB75 driver library for stage 2
- [Waveshare ESP32-S3-RGB-Matrix Arduino guide](https://docs.waveshare.com/ESP32-S3-RGB-Matrix/Arduino) - pin settings for the stage 2 driver board (not yet read in full)
- [Shopping list and build order](https://claude.ai/artifact/PHJodN92D1ibZczTqX8yzz) - the parts page made during brainstorming

## Reference Code

Tap point, `src/render/render_pipeline.cpp:324-330`:

```cpp
  RenderPass(pe, src, &pe->pingPong[writeIdx], pe->fxaaShader, NULL);
  src = &pe->pingPong[writeIdx];
  writeIdx = 1 - writeIdx;

  RenderPass(pe, src, &pe->pingPong[writeIdx], pe->gammaShader, SetupGamma);
  RenderUtilsDrawFullscreenQuad(pe->pingPong[writeIdx].texture, pe->screenWidth,
                                pe->screenHeight);
}
```

DDP constants and header, verbatim from WLED `ESPAsyncE131.h`:

```cpp
#define DDP_DEFAULT_PORT    4048
#define DDP_HEADER_LEN 10
#define DDP_SYNCPACKET_LEN 10

#define DDP_FLAGS_VER     0xc0    // version mask
#define DDP_FLAGS_VER1    0x40    // version=1
#define DDP_FLAGS_PUSH    0x01
#define DDP_FLAGS_QUERY   0x02    // unsupported - used by XLights for auto-discovery
#define DDP_FLAGS_REPLY   0x04    // unsupported - response packet from another display
#define DDP_FLAGS_STORAGE 0x08    // unsupported - show data from a storage unit instead of from packet data field. Data field defines storage unit (by name, number, URL or whatever mechanism wanted).
#define DDP_FLAGS_TIME    0x10

#define DDP_CHANNELS_PER_PACKET 1440 // 480 leds

#define DDP_TYPE_RGB24  0x0B // 00 001 011 (RGB , 8 bits per channel, 3 channels)
#define DDP_TYPE_RGBW32 0x1B // 00 011 011 (RGBW, 8 bits per channel, 4 channels)
#define DDP_TYPE_LEGACY 0x01 // 00 000 001 legacy RGB 8bit definition
#define DDP_TYPE_UNDEF  0x00 // type and bit depth undefined

// DDP Source or Destination ID (header byte 3)
#define DDP_ID_DISPLAY  1    // default output device
#define DDP_ID_CONTROL  246  // JSON control (not implemented)
#define DDP_ID_CONFIG   250  // JSON config (not implemented)
#define DDP_ID_STATUS   251  // JSON status (not implemented)
#define DDP_ID_ALL      255  // all devices
```

```cpp
  struct { //DDP Header
    uint8_t flags;
    uint8_t sequenceNum;
    uint8_t dataType;
    uint8_t destination;
    uint32_t channelOffset;
    uint16_t dataLen;
    uint8_t data[1];
  } __attribute__((packed));
```

WLED's receiver, verbatim from `e131.cpp`:

```cpp
static void handleDDPPacket(e131_packet_t* p, size_t packetLen) {
  static bool ddpSeenPush = false;  // have we seen a push yet?
  int lastPushSeq = e131LastSequenceNumber[0];

  if (packetLen < DDP_HEADER_LEN) return; // too short to safely read any DDP header fields

  // reject unsupported color data types (only RGB and RGBW are supported)
  //uint8_t maskedType = p->dataType & 0x3F; // mask out custom and reserved flags, only type bits are relevant
  //if (maskedType != DDP_TYPE_RGB24 && maskedType != DDP_TYPE_RGBW32) return;

  // note: for maximum compatibility we do not reject unknonw or malformed data types but simply default to RGB24 and check there is enough data available in the packet to do so
  //       also we assume 8bit per channel and currently do not support other bit depths

  // reject control, status and config packets (not implemented)
  if (p->destination == DDP_ID_CONTROL || p->destination == DDP_ID_STATUS || p->destination == DDP_ID_CONFIG) return;

  // reject query and response packets (not implemented)
  if (p->flags & (DDP_FLAGS_QUERY | DDP_FLAGS_REPLY)) return;

  bool push = p->flags & DDP_FLAGS_PUSH; // push flag means "render now"
  if (!push && (p->flags & DDP_FLAGS_STORAGE)) return; // reject "from storage" flag but still let the push flag pass if set along with it

  //reject late packets belonging to previous frame (assuming 4 packets max. before push, if more are used and packets are very late, they are still accepted)
  if (e131SkipOutOfSequence && lastPushSeq) {
    int sn = p->sequenceNum & 0xF; // sequence number is 4 bits, 1-15, 0 means unused
    if (sn) {
      if (lastPushSeq > 5) {
        if (sn > (lastPushSeq -5) && sn < lastPushSeq) return;
      } else {
        if (sn > (10 + lastPushSeq) || sn < lastPushSeq) return;
      }
    }
  }

  unsigned ddpChannelsPerLed = 3; // default to RGB
  if ((p->dataType & 0b00111000)>>3 == 0b011) ddpChannelsPerLed = 4; // RGBW data type (see DDP protocol definition)

  uint32_t start =  htonl(p->channelOffset) / ddpChannelsPerLed;
  start += DMXAddress / ddpChannelsPerLed;
  uint16_t dataLen = htons(p->dataLen);
  unsigned stop = start + dataLen / ddpChannelsPerLed;
  uint8_t* data = p->data;
  unsigned c = 0;
  if (p->flags & DDP_FLAGS_TIME) c = 4; //packet has timecode flag, we do not support it, but data starts 4 bytes later

  // ensure the received packet is at least as long as the header claims
  if (packetLen < DDP_HEADER_LEN + c + dataLen) {
    DEBUG_PRINTLN(F("DDP packet incomplete"));
    return;
  }

  unsigned numLeds = stop - start; // stop >= start is guaranteed
  unsigned maxDataIndex = numLeds * ddpChannelsPerLed; // validate bounds before accessing data array
  if (maxDataIndex > dataLen) {
    DEBUG_PRINTLN(F("DDP packet data bounds exceeded, rejecting."));
    return;
  }

  if (realtimeMode != REALTIME_MODE_DDP) ddpSeenPush = false; // just starting, no push yet
  realtimeLock(realtimeTimeoutMs, REALTIME_MODE_DDP);

  if (!realtimeOverride) {
    for (unsigned i = start; i < stop; i++, c += ddpChannelsPerLed) {
      setRealtimePixel(i, data[c], data[c+1], data[c+2], ddpChannelsPerLed >3 ? data[c+3] : 0);
    }
  }

  ddpSeenPush |= push;
  if (!ddpSeenPush || push) { // if we've never seen a push, or this is one, render display
    e131NewData = true;
    int sn = p->sequenceNum & 0xF;
    if (sn) e131LastSequenceNumber[0] = sn;
  }
}
```

## Algorithm

### Architecture

Two codebases:

- **AudioJones output module** (this repo, new `src/output/`): produces and sends frames.
- **Firmware** (PlatformIO project): receives frames and drives LEDs. WLED stands in for it during first hardware bring-up.

The wire format is DDP on both sides, so the PC sender is written once and works against WLED, the hand-written firmware, and the stage 2 panel.

### Wire format (sender obligations)

Derived from the WLED reference above:

- UDP, port 4048, one or more packets per frame
- 10-byte header, then pixel data
- Byte 0 `flags`: `0x40` (version 1); `0x41` (version 1 + push) on the last packet of a frame
- Byte 1 `sequenceNum`: low 4 bits, 1-15, 0 means unused
- Byte 2 `dataType`: `0x0B` (RGB, 8 bits per channel)
- Byte 3 `destination`: `1` (default display)
- Bytes 4-7 `channelOffset`: byte offset of this packet's data within the frame, big-endian
- Bytes 8-9 `dataLen`: data bytes in this packet, big-endian
- At most 1440 data bytes (480 pixels) per packet
- No timecode
- Pixel order: row-major from the top-left, 3 bytes per pixel, R then G then B

Frame sizes: 16x16 is 768 bytes, one packet with push set. 64x64 is 12,288 bytes, nine packets (eight of 1440 and one of 768), push set on the ninth.

The PC always sends plain row-major frames. The receiver owns the physical layout (serpentine order, rotation), because it is the side that knows its hardware. WLED does this through its 2D matrix setup; the hand-written firmware does it with a pixel map.

### AudioJones side

| Piece | Location | Responsibility |
|---|---|---|
| Downsample, readback, color prep | new `src/output/led_output.cpp/.h` | Owns the downsample chain, reads the small frame to the CPU, flips rows, applies LED gamma and brightness, hands bytes to the sender |
| UDP sender | new `src/output/udp_sender.cpp/.h` | Socket lifecycle and DDP packetization |
| Tap | `src/render/render_pipeline.cpp` | One call after the gamma pass, passing the final texture |
| Lifecycle | `src/main.cpp` | Init/Uninit pair held on `AppContext`, following the existing module pattern |
| UI | new `src/ui/imgui_led.cpp`, called from `src/main.cpp` | Enable toggle, target address, size, brightness, gamma, preview of the outgoing frame |
| Build | `CMakeLists.txt:103` | Link `ws2_32` |

Downsample chain. A single bilinear draw from 1920x1080 to 16x16 samples only four source texels per LED and shimmers. The module owns a chain of render textures, each half the size of the previous (a bilinear half-size draw is an exact 2x2 box average), ending with one bilinear draw to the target size. The chain textures are standard 8-bit RGBA. The final frame is 32-bit float and can exceed 1.0, so the first draw into the chain clamps to what the monitor shows before any averaging happens. The chain is rebuilt on window resize and when the target size changes. No shared pipeline texture is modified.

Readback. Read the target-size texture back each sent frame (`LoadImageFromTexture`, freed after packing). Render textures come back bottom row first, so rows are flipped while packing into the RGB byte buffer.

Color prep. LED brightness is linear and monitors are not. A 256-entry lookup table built from the LED gamma and brightness settings is applied on the CPU after readback. This is separate from the pipeline's existing gamma shader, which is a display adjustment and stays as is.

Sockets. The Windows socket headers and `raylib.h` define conflicting names, so `udp_sender.cpp` must not include `raylib.h`, directly or through other project headers. Its header exposes only plain C types.

Preview. The UI panel draws the target-size texture scaled up with point filtering, so the outgoing frame is visible without hardware.

### Firmware side

First version (stage 1, Arduino framework with FastLED):

1. Set the power cap: `FastLED.setMaxPowerInVoltsAndMilliamps(5, 3000)`
2. Join WiFi
3. Listen on UDP port 4048
4. Per packet: validate length against the 10-byte header, read offset and length (big-endian), copy data into the frame buffer at that offset
5. On a push packet: map row-major pixels through the serpentine pixel map and show the frame
6. Black out if no packet arrives for a timeout period

Later firmware stages, in order:

- Replace FastLED with a hand-written WS2812 driver on the ESP32 RMT peripheral, verified with a logic analyzer
- Stage 2 target: 64x64 HUB75 panel through ESP32-HUB75-MatrixPanel-DMA on the Waveshare driver board, same DDP receiver
- Standalone mode: I2S MEMS microphone and on-device FFT, no PC

### Hardware

Ordered 2026-11-24 from Amazon (stage 1):

- ESP32-S3-DevKitC-1-N8R8 clone, single USB-C port (CH343 + CH334)
- BTF-Lighting WS2812B ECO 16x16 flexible matrix, 5V
- BTF-Lighting 5V 10A power supply, 5.5x2.1 mm barrel plug, ETL listed
- Barrel jack to screw terminal adapters (2 male + 2 female)
- SN74AHCT125N level shifters (10)
- BTF-Lighting JST-SM 3-pin connector pairs (20)
- BOJACK breadboard kit, jumper wire kit, electrolytic capacitor kit (0.1-1000 uF), resistor kit

Not ordered yet: Waveshare RGB-Matrix-P3-64x64 panel and Waveshare ESP32-S3-RGB-Matrix driver board (stage 2), USB logic analyzer (RMT stage). A multimeter is required for the polarity check; whether one is on hand is unconfirmed.

Board notes: GPIO 35, 36, 37 are taken by the PSRAM on R8 modules. The onboard RGB LED is a WS2812 on GPIO 48 or 38 depending on revision, and some clones leave it disconnected behind a solder pad marked "RGB". If no COM port appears on Windows, install WCH's CH343 driver.

Stage 1 wiring:

| From | To |
|---|---|
| Supply + | Matrix 5V (red) and 74AHCT125 pin 14 |
| Supply - | Matrix GND (white), ESP32 GND, 74AHCT125 pins 7 and 1 |
| 1000 uF capacitor | Across supply + and -, striped leg to - |
| ESP32 GPIO 5 | 74AHCT125 pin 2 |
| 74AHCT125 pin 3 | 330 ohm resistor (220-470 works), then matrix DIN (green) |
| ESP32 USB | PC |

Wire colors vary by batch; the labels printed on the matrix are authoritative.

### Bring-up order

1. Build the AudioJones module; verify against a PC-side receiver script (before hardware)
2. Toolchain: VS Code + PlatformIO on the Windows side; blink the onboard LED
3. Wire the matrix; multimeter check; FastLED single-dot test for serpentine order
4. Flash WLED from install.wled.me; confirm patterns, then AudioJones frames over DDP
5. Write the receiver firmware; swap it in for WLED
6. Stage 2 panel
7. Hand-written RMT driver

### Verifiable before hardware

- Module builds; frame rate holds with LED output enabled
- UI preview shows correct orientation, flip, gamma and brightness
- A PC-side UDP receiver script on port 4048 reassembles and draws frames that match the preview
- 64x64 mode exercises the nine-packet split against the same script
- Which presets stay readable at 16x16

Requires hardware: wiring and power, router reachability between PC and ESP32, physical serpentine order, real LED color and gamma tuning, all firmware.

## Parameters

Hardware settings, not modulatable. Defaults are starting points to confirm during planning.

| Parameter | Type | Range | Default | Effect |
|-----------|------|-------|---------|--------|
| enabled | bool | - | false | Turns the downsample, readback and send on or off |
| host | string | IPv4 address | empty | Receiver's address |
| port | int | 1-65535 | 4048 | UDP port (DDP standard) |
| width | int | 1-128 | 16 | Output columns |
| height | int | 1-128 | 16 | Output rows |
| brightness | float | 0.0-1.0 | 1.0 | Scales output before sending; higher is brighter |
| gamma | float | 1.0-3.0 | 2.2 | LED gamma curve; higher darkens midtones |

## Notes

Open decisions for planning:

- **Settings persistence.** These describe hardware, not a look, so they should not change on preset load. No app-level settings file exists; the only non-preset file is `audiojones_layout.ini` (`src/main.cpp:263`). Needs a new small settings file or another home.
- **Aspect ratio.** The window is 16:9 and both displays are square. Center-crop keeps circles round and is the working assumption; squashing the full frame is the other option. The crop is the source rectangle of the first downsample draw.
- **Firmware location.** A `firmware/` folder in this repo keeps the protocol in one place; a separate repo keeps toolchains apart. Working assumption is `firmware/`.
- **Send rate.** Send every rendered frame (60 fps) or cap lower.

Unverified, check during bring-up:

- WLED has a sync setting controlling gamma on realtime data. Gamma must be applied once, either in AudioJones or in WLED, not both.
- Waveshare's guide says the HUB75 library's default ESP32-S3 pins match their driver board except the E address line. Read the guide before stage 2.
- The barrel adapters' current rating is not stated; connectors of this type are typically good for about 5A.
- "ECO" is BTF-Lighting's budget line and may have a shorter lifespan.

Performance:

- Synchronous readback flushes the GPU pipeline. At 16x16 and 64x64 the copy itself is negligible; measure the stall with the existing profiler. Asynchronous readback is the fallback if it costs frame time.
- Data rates: 16x16 at 60 fps is about 46 KB/s; 64x64 at 60 fps is about 6 Mbit/s.
- UDP does not resend. A dropped packet means a skipped or partially stale frame until the next one.

Network:

- The ESP32 is 2.4 GHz only. Guest networks and some mesh routers block device-to-device traffic.
- Flashing happens from the Windows side; WSL does not see USB serial devices without extra setup.
- USB serial is the fallback transport if WiFi is unreliable.

Safety (5V is not a shock hazard; the hazard is heat from current):

- LED power never goes through the breadboard or thin jumper wires. Matrix power leads go straight into the screw terminal.
- Unplug the supply before changing any wiring.
- Confirm 5V and polarity at the screw terminals with a multimeter before connecting the matrix. Reversed power destroys it.
- Capacitor striped leg to negative; a reversed electrolytic can pop.
- Set the 3A firmware power cap before the first full-frame test. 256 pixels at full white can ask for 15A.
- Tighten screw terminals and tug-test each wire. No stray strands across terminals.
- Touch-test connectors, wires and supply after ten minutes. Do not leave it running unattended until it passes repeatedly.
- The 74AHCT125 part number matters: 74HC125 and 74AHC125 do not reliably read a 3.3V signal.

Preset fit: fine filament and texture detail is lost at 16x16 and mostly lost at 64x64. Bold shapes, color fields and feedback trails carry. A diffuser in front of the LEDs helps.

WLED's source above documents the wire format and receiver behavior only. Check WLED's license before copying any of its code into the firmware.
