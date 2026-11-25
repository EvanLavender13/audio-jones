#ifndef LED_OUTPUT_CONFIG_H
#define LED_OUTPUT_CONFIG_H

#include <math.h>
#include <stdbool.h>

#define LED_OUTPUT_HOST_MAX 64
#define LED_OUTPUT_SIZE_MIN 1
#define LED_OUTPUT_SIZE_MAX 128
#define LED_OUTPUT_PORT_MIN 1
#define LED_OUTPUT_PORT_MAX 65535
#define LED_OUTPUT_DEFAULT_PORT 4048
#define LED_OUTPUT_BRIGHTNESS_MIN 0.0f
#define LED_OUTPUT_BRIGHTNESS_MAX 1.0f
#define LED_OUTPUT_GAMMA_MIN 1.0f
#define LED_OUTPUT_GAMMA_MAX 3.0f

struct LedOutputConfig {
  bool enabled = false;
  char host[LED_OUTPUT_HOST_MAX] = ""; // IPv4 dotted-quad of the receiver
  int port = LED_OUTPUT_DEFAULT_PORT;  // UDP port (1-65535)
  int width = 16;                      // LED columns (1-128)
  int height = 16;                     // LED rows (1-128)
  float brightness = 1.0f;             // Output scale (0.0-1.0)
  float gamma = 2.2f;                  // LED gamma curve (1.0-3.0)
};

inline int LedOutputClampInt(int v, int lo, int hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

// fmaxf/fminf discard NaN, so a corrupt float falls back to the range bound
inline void LedOutputConfigClamp(LedOutputConfig *c) {
  c->port =
      LedOutputClampInt(c->port, LED_OUTPUT_PORT_MIN, LED_OUTPUT_PORT_MAX);
  c->width =
      LedOutputClampInt(c->width, LED_OUTPUT_SIZE_MIN, LED_OUTPUT_SIZE_MAX);
  c->height =
      LedOutputClampInt(c->height, LED_OUTPUT_SIZE_MIN, LED_OUTPUT_SIZE_MAX);
  c->brightness = fminf(fmaxf(c->brightness, LED_OUTPUT_BRIGHTNESS_MIN),
                        LED_OUTPUT_BRIGHTNESS_MAX);
  c->gamma = fminf(fmaxf(c->gamma, LED_OUTPUT_GAMMA_MIN), LED_OUTPUT_GAMMA_MAX);
}

#endif // LED_OUTPUT_CONFIG_H
