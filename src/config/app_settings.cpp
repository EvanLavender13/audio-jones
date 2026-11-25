#include "app_settings.h"
#include <fstream>
#include <nlohmann/json.hpp>
#include <string.h>
#include <string>

using json = nlohmann::json;

static void to_json(json &j, const LedOutputConfig &c) {
  j = json{{"enabled", c.enabled}, {"host", std::string(c.host)},
           {"port", c.port},       {"width", c.width},
           {"height", c.height},   {"brightness", c.brightness},
           {"gamma", c.gamma}};
}

static void from_json(const json &j, LedOutputConfig &c) {
  c = LedOutputConfig{};
  c.enabled = j.value("enabled", c.enabled);
  const std::string host = j.value("host", std::string(c.host));
  strncpy(c.host, host.c_str(), LED_OUTPUT_HOST_MAX - 1);
  c.host[LED_OUTPUT_HOST_MAX - 1] = '\0';
  c.port = j.value("port", c.port);
  c.width = j.value("width", c.width);
  c.height = j.value("height", c.height);
  c.brightness = j.value("brightness", c.brightness);
  c.gamma = j.value("gamma", c.gamma);
}

bool AppSettingsLoad(AppSettings *settings, const char *filepath) {
  *settings = AppSettings{};
  try {
    std::ifstream file(filepath);
    if (!file.is_open()) {
      return false;
    }
    const json j = json::parse(file);
    if (!j.contains("ledOutput")) {
      return false;
    }
    LedOutputConfig led;
    from_json(j.at("ledOutput"), led);
    LedOutputConfigClamp(&led);
    settings->ledOutput = led;
    return true;
  } catch (...) {
    return false;
  }
}

bool AppSettingsSave(const AppSettings *settings, const char *filepath) {
  try {
    json led;
    to_json(led, settings->ledOutput);
    const json j = {{"ledOutput", led}};
    std::ofstream file(filepath);
    if (!file.is_open()) {
      return false;
    }
    file << j.dump(2);
    return true;
  } catch (...) {
    return false;
  }
}
