#ifndef APP_SETTINGS_H
#define APP_SETTINGS_H

#include "config/led_output_config.h"
#include <stdbool.h>

#define APP_SETTINGS_PATH "audiojones_settings.json"

struct AppSettings {
  LedOutputConfig ledOutput;
};

// Load settings from file. Returns true on success; leaves defaults on failure.
bool AppSettingsLoad(AppSettings *settings, const char *filepath);

// Save settings to file. Returns true on success.
bool AppSettingsSave(const AppSettings *settings, const char *filepath);

#endif // APP_SETTINGS_H
