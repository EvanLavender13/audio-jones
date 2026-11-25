// LED output: downsamples the final frame and streams it as DDP over UDP

#ifndef LED_OUTPUT_H
#define LED_OUTPUT_H

#include "raylib.h"
#include <stdbool.h>

struct LedOutputConfig;

typedef enum {
  LED_OUTPUT_STATUS_DISABLED,
  LED_OUTPUT_STATUS_NO_TARGET, // enabled, host empty or not a valid IPv4
  LED_OUTPUT_STATUS_SENDING,
  LED_OUTPUT_STATUS_SOCKET_ERROR, // socket unavailable or last send failed
} LedOutputStatus;

typedef struct LedOutput LedOutput;

// Allocates the sender; returns NULL only on allocation failure
LedOutput *LedOutputInit(const LedOutputConfig *config);

// Releases GPU textures and the sender
void LedOutputUninit(LedOutput *led);

// Downsamples the frame to the LED grid, updates the preview and sends DDP
void LedOutputProcess(LedOutput *led, const Texture2D &finalFrame);

// Current status for the UI
LedOutputStatus LedOutputGetStatus(const LedOutput *led);

// Simulated LED look of the last frame; id 0 until the first enabled frame
Texture2D LedOutputGetPreview(const LedOutput *led);

#endif // LED_OUTPUT_H
