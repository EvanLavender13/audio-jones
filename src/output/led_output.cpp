#include "led_output.h"
#include "config/led_output_config.h"
#include "output/udp_sender.h"
#include "raylib.h"
#include "rlgl.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define LED_CHAIN_MAX 16
// Monitor response the preview compensates for; LEDs emit linearly
#define LED_PREVIEW_DISPLAY_GAMMA 2.2f

struct LedOutput {
  const LedOutputConfig *config; // owned by AppContext, outlives this struct
  UdpSender *sender;             // NULL when the socket could not be opened
  RenderTexture2D chain[LED_CHAIN_MAX];
  int chainCount;
  RenderTexture2D target; // ledWidth x ledHeight
  Texture2D preview;      // R8G8B8, simulated LED look; id 0 until first frame
  int srcWidth;           // sizes the chain was built for
  int srcHeight;
  int ledWidth;
  int ledHeight;
  unsigned char frameBytes[LED_OUTPUT_SIZE_MAX * LED_OUTPUT_SIZE_MAX * 3];
  unsigned char previewBytes[LED_OUTPUT_SIZE_MAX * LED_OUTPUT_SIZE_MAX * 3];
  unsigned char previewLut[256];
  unsigned char lut[256];
  float lutGamma; // values the LUT was built from
  float lutBrightness;
  char targetHost[LED_OUTPUT_HOST_MAX]; // last host/port given to the sender
  int targetPort;
  bool targetValid;
  LedOutputStatus status;
};

typedef struct {
  int x;
  int y;
  int w;
  int h;
} CropRect;

static float ClampFloat(float v, float lo, float hi) {
  if (v < lo) {
    return lo;
  }
  if (v > hi) {
    return hi;
  }
  return v;
}

static CropRect ComputeCrop(int srcW, int srcH, int ledW, int ledH) {
  CropRect crop;
  crop.w = LedOutputClampInt(srcH * ledW / ledH, 1, srcW);
  crop.h = LedOutputClampInt(srcW * ledH / ledW, 1, srcH);
  crop.x = (srcW - crop.w) / 2;
  crop.y = (srcH - crop.h) / 2;
  return crop;
}

static void UnloadChain(LedOutput *led) {
  for (int i = 0; i < led->chainCount; i++) {
    UnloadRenderTexture(led->chain[i]);
    led->chain[i] = {};
  }
  led->chainCount = 0;
  if (led->target.id != 0) {
    UnloadRenderTexture(led->target);
    led->target = {};
  }
  if (led->preview.id != 0) {
    UnloadTexture(led->preview);
    led->preview = {};
  }
}

static void RebuildChain(LedOutput *led, int srcW, int srcH, int ledW,
                         int ledH) {
  UnloadChain(led);

  const CropRect crop = ComputeCrop(srcW, srcH, ledW, ledH);
  int w = crop.w;
  int h = crop.h;
  while (w / 2 > ledW && h / 2 > ledH && led->chainCount < LED_CHAIN_MAX) {
    w /= 2;
    h /= 2;
    const RenderTexture2D level = LoadRenderTexture(w, h);
    SetTextureFilter(level.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(level.texture, TEXTURE_WRAP_CLAMP);
    led->chain[led->chainCount++] = level;
  }
  led->target = LoadRenderTexture(ledW, ledH);

  memset(led->frameBytes, 0, sizeof(led->frameBytes));
  memset(led->previewBytes, 0, sizeof(led->previewBytes));
  Image img = {};
  img.data = led->previewBytes;
  img.width = ledW;
  img.height = ledH;
  img.mipmaps = 1;
  img.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8;
  led->preview = LoadTextureFromImage(img);
  SetTextureFilter(led->preview, TEXTURE_FILTER_POINT);

  led->srcWidth = srcW;
  led->srcHeight = srcH;
  led->ledWidth = ledW;
  led->ledHeight = ledH;
}

static void DrawLevel(const Texture2D &src, const Rectangle &srcRect,
                      const RenderTexture2D &dest) {
  const Rectangle destRect = {0.0f, 0.0f,
                              static_cast<float>(dest.texture.width),
                              static_cast<float>(dest.texture.height)};
  BeginTextureMode(dest);
  DrawTexturePro(src, srcRect, destRect, {0.0f, 0.0f}, 0.0f, WHITE);
  EndTextureMode();
}

static Rectangle FullRect(const Texture2D &tex) {
  return {0.0f, 0.0f, static_cast<float>(tex.width),
          -static_cast<float>(tex.height)};
}

static void DrawChain(const LedOutput *led, const Texture2D &source) {
  const CropRect crop =
      ComputeCrop(led->srcWidth, led->srcHeight, led->ledWidth, led->ledHeight);
  const Rectangle cropRect = {
      static_cast<float>(crop.x), static_cast<float>(crop.y),
      static_cast<float>(crop.w), -static_cast<float>(crop.h)};

  if (led->chainCount == 0) {
    DrawLevel(source, cropRect, led->target);
    return;
  }

  DrawLevel(source, cropRect, led->chain[0]);
  for (int i = 1; i < led->chainCount; i++) {
    const Texture2D &prev = led->chain[i - 1].texture;
    DrawLevel(prev, FullRect(prev), led->chain[i]);
  }
  const Texture2D &last = led->chain[led->chainCount - 1].texture;
  DrawLevel(last, FullRect(last), led->target);
}

static void BuildLut(LedOutput *led) {
  const float gammaRaw = led->config->gamma;
  const float brightnessRaw = led->config->brightness;
  if (gammaRaw == led->lutGamma && brightnessRaw == led->lutBrightness) {
    return;
  }
  const float gamma =
      ClampFloat(gammaRaw, LED_OUTPUT_GAMMA_MIN, LED_OUTPUT_GAMMA_MAX);
  const float brightness = ClampFloat(brightnessRaw, LED_OUTPUT_BRIGHTNESS_MIN,
                                      LED_OUTPUT_BRIGHTNESS_MAX);
  for (int v = 0; v < 256; v++) {
    const float norm = static_cast<float>(v) / 255.0f;
    const float out = roundf(255.0f * brightness * powf(norm, gamma));
    led->lut[v] = static_cast<unsigned char>(ClampFloat(out, 0.0f, 255.0f));
  }
  led->lutGamma = gammaRaw;
  led->lutBrightness = brightnessRaw;
}

// Readback is bottom row first; LEDs expect top-left row-major RGB
static void PackFrame(LedOutput *led, const unsigned char *rgba) {
  const int ledW = led->ledWidth;
  const int ledH = led->ledHeight;
  for (int y = 0; y < ledH; y++) {
    const int srcRow = ledH - 1 - y;
    for (int x = 0; x < ledW; x++) {
      const size_t srcIndex = static_cast<size_t>(srcRow * ledW + x) * 4;
      const size_t dstIndex = static_cast<size_t>(y * ledW + x) * 3;
      const unsigned char *src = &rgba[srcIndex];
      unsigned char *dst = &led->frameBytes[dstIndex];
      dst[0] = led->lut[src[0]];
      dst[1] = led->lut[src[1]];
      dst[2] = led->lut[src[2]];
    }
  }
}

static void SyncTarget(LedOutput *led) {
  const LedOutputConfig *cfg = led->config;
  if (strncmp(cfg->host, led->targetHost, LED_OUTPUT_HOST_MAX) == 0 &&
      cfg->port == led->targetPort) {
    return;
  }
  strncpy(led->targetHost, cfg->host, LED_OUTPUT_HOST_MAX - 1);
  led->targetHost[LED_OUTPUT_HOST_MAX - 1] = '\0';
  led->targetPort = cfg->port;
  led->targetValid =
      led->sender != NULL &&
      UdpSenderSetTarget(led->sender, led->targetHost, led->targetPort);
}

static void SendFrame(LedOutput *led) {
  if (led->sender == NULL) {
    led->status = LED_OUTPUT_STATUS_SOCKET_ERROR;
    return;
  }
  if (!led->targetValid) {
    led->status = LED_OUTPUT_STATUS_NO_TARGET;
    return;
  }
  const int byteCount = led->ledWidth * led->ledHeight * 3;
  led->status = UdpSenderSendDdpFrame(led->sender, led->frameBytes, byteCount)
                    ? LED_OUTPUT_STATUS_SENDING
                    : LED_OUTPUT_STATUS_SOCKET_ERROR;
}

static void BuildPreviewLut(LedOutput *led) {
  for (int v = 0; v < 256; v++) {
    const float norm = static_cast<float>(v) / 255.0f;
    const float out =
        roundf(255.0f * powf(norm, 1.0f / LED_PREVIEW_DISPLAY_GAMMA));
    led->previewLut[v] = static_cast<unsigned char>(out);
  }
}

static void UpdatePreview(LedOutput *led) {
  const int byteCount = led->ledWidth * led->ledHeight * 3;
  for (int i = 0; i < byteCount; i++) {
    led->previewBytes[i] = led->previewLut[led->frameBytes[i]];
  }
  UpdateTexture(led->preview, led->previewBytes);
}

LedOutput *LedOutputInit(const LedOutputConfig *config) {
  LedOutput *led = static_cast<LedOutput *>(calloc(1, sizeof(LedOutput)));
  if (led == NULL) {
    return NULL;
  }
  led->config = config;
  led->sender = UdpSenderInit();
  if (led->sender == NULL) {
    TraceLog(LOG_WARNING, "LED_OUTPUT: Failed to open UDP socket");
  }
  BuildPreviewLut(led);
  led->lutGamma = -1.0f;
  led->lutBrightness = -1.0f;
  led->targetPort = -1;
  led->status = LED_OUTPUT_STATUS_DISABLED;
  return led;
}

void LedOutputUninit(LedOutput *led) {
  if (led == NULL) {
    return;
  }
  UnloadChain(led);
  if (led->sender != NULL) {
    UdpSenderUninit(led->sender);
  }
  free(led);
}

void LedOutputProcess(LedOutput *led, const Texture2D &finalFrame) {
  if (led == NULL || finalFrame.id == 0 || finalFrame.width <= 0 ||
      finalFrame.height <= 0) {
    return;
  }
  const LedOutputConfig *cfg = led->config;
  if (!cfg->enabled) {
    led->status = LED_OUTPUT_STATUS_DISABLED;
    return;
  }

  const int ledW =
      LedOutputClampInt(cfg->width, LED_OUTPUT_SIZE_MIN, LED_OUTPUT_SIZE_MAX);
  const int ledH =
      LedOutputClampInt(cfg->height, LED_OUTPUT_SIZE_MIN, LED_OUTPUT_SIZE_MAX);
  if (finalFrame.width != led->srcWidth ||
      finalFrame.height != led->srcHeight || ledW != led->ledWidth ||
      ledH != led->ledHeight) {
    RebuildChain(led, finalFrame.width, finalFrame.height, ledW, ledH);
  }

  DrawChain(led, finalFrame);

  // LoadImageFromTexture logs at INFO on every call
  void *readback = rlReadTexturePixels(led->target.texture.id, ledW, ledH,
                                       led->target.texture.format);
  if (readback == NULL) {
    return;
  }
  BuildLut(led);
  PackFrame(led, static_cast<const unsigned char *>(readback));
  MemFree(readback);

  UpdatePreview(led);

  SyncTarget(led);
  SendFrame(led);
}

LedOutputStatus LedOutputGetStatus(const LedOutput *led) {
  if (led == NULL) {
    return LED_OUTPUT_STATUS_DISABLED;
  }
  return led->status;
}

Texture2D LedOutputGetPreview(const LedOutput *led) {
  if (led == NULL) {
    return {};
  }
  return led->preview;
}
