#include "config/led_output_config.h"
#include "imgui.h"
#include "output/led_output.h"
#include "rlImGui.h"
#include "ui/imgui_panels.h"
#include "ui/theme.h"

static const char *StatusText(LedOutputStatus status) {
  switch (status) {
  case LED_OUTPUT_STATUS_NO_TARGET:
    return "No valid address";
  case LED_OUTPUT_STATUS_SENDING:
    return "Sending";
  case LED_OUTPUT_STATUS_SOCKET_ERROR:
    return "Socket error";
  case LED_OUTPUT_STATUS_DISABLED:
  default:
    return "Disabled";
  }
}

static bool DrawTarget(LedOutputConfig *cfg, const LedOutput *led) {
  bool committed = false;
  ImGui::SeparatorText("Target");

  if (ImGui::Checkbox("Enabled", &cfg->enabled)) {
    committed = true;
  }

  ImGui::InputText("Address", cfg->host, sizeof(cfg->host));
  committed |= ImGui::IsItemDeactivatedAfterEdit();

  ImGui::InputInt("Port", &cfg->port);
  committed |= ImGui::IsItemDeactivatedAfterEdit();

  ImGui::TextColored(Theme::TEXT_SECONDARY, "%s",
                     StatusText(LedOutputGetStatus(led)));
  return committed;
}

static bool DrawGeometry(LedOutputConfig *cfg) {
  bool committed = false;
  ImGui::SeparatorText("Geometry");

  ImGui::SliderInt("Width", &cfg->width, LED_OUTPUT_SIZE_MIN,
                   LED_OUTPUT_SIZE_MAX);
  committed |= ImGui::IsItemDeactivatedAfterEdit();

  ImGui::SliderInt("Height", &cfg->height, LED_OUTPUT_SIZE_MIN,
                   LED_OUTPUT_SIZE_MAX);
  committed |= ImGui::IsItemDeactivatedAfterEdit();

  return committed;
}

static bool DrawColor(LedOutputConfig *cfg) {
  bool committed = false;
  ImGui::SeparatorText("Color");

  ImGui::SliderFloat("Brightness", &cfg->brightness, LED_OUTPUT_BRIGHTNESS_MIN,
                     LED_OUTPUT_BRIGHTNESS_MAX, "%.2f");
  committed |= ImGui::IsItemDeactivatedAfterEdit();

  ImGui::SliderFloat("Gamma", &cfg->gamma, LED_OUTPUT_GAMMA_MIN,
                     LED_OUTPUT_GAMMA_MAX, "%.2f");
  committed |= ImGui::IsItemDeactivatedAfterEdit();

  return committed;
}

static void DrawPreview(const LedOutput *led) {
  ImGui::SeparatorText("Preview");

  const Texture2D preview = LedOutputGetPreview(led);
  if (preview.id == 0) {
    ImGui::TextColored(Theme::TEXT_SECONDARY, "Enable output to preview");
    return;
  }

  const float availW = ImGui::GetContentRegionAvail().x;
  const float aspect =
      static_cast<float>(preview.height) / static_cast<float>(preview.width);
  rlImGuiImageSize(&preview, static_cast<int>(availW),
                   static_cast<int>(availW * aspect));
}

bool ImGuiDrawLedPanel(LedOutputConfig *cfg, const LedOutput *led) {
  if (!ImGui::Begin("LED")) {
    ImGui::End();
    return false;
  }

  bool committed = false;
  committed |= DrawTarget(cfg, led);
  committed |= DrawGeometry(cfg);
  committed |= DrawColor(cfg);
  LedOutputConfigClamp(cfg);
  DrawPreview(led);

  ImGui::End();
  return committed;
}
