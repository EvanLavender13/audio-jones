#include "imgui.h"
#include "raylib.h"
#include "rlImGui.h"

#include "analysis/analysis_pipeline.h"
#include "audio/audio.h"
#include "audio/audio_config.h"
#include "automation/drawable_params.h"
#include "automation/lfo.h"
#include "automation/mod_bus.h"
#include "automation/mod_sources.h"
#include "automation/modulation_engine.h"
#include "automation/param_registry.h"
#include "config/app_configs.h"
#include "config/app_settings.h"
#include "config/constants.h"
#include "output/led_output.h"
#include "render/drawable.h"
#include "render/post_effect.h"
#include "render/profiler.h"
#include "render/render_pipeline.h"
#include "ui/imgui_panels.h"
#include "ui/loading_screen.h"
#include "ui/ui_units.h"
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct AppContext {
  AnalysisPipeline analysis;
  DrawableState drawableState;
  PostEffect *postEffect;
  AudioCapture *capture;
  AudioConfig audio;

  Drawable drawables[MAX_DRAWABLES];
  int drawableCount;
  int selectedDrawable;

  float updateAccumulator;
  bool uiVisible;
  ModSources modSources;
  LFOState modLFOs[NUM_LFOS];
  LFOConfig modLFOConfigs[NUM_LFOS];
  ModBusState modBusStates[NUM_MOD_BUSES];
  ModBusConfig modBusConfigs[NUM_MOD_BUSES];
  Profiler profiler;
  AppSettings settings;
  LedOutput *ledOutput;
} AppContext;

static void AppContextUninit(AppContext *ctx) {
  if (ctx == NULL) {
    return;
  }
  if (ctx->ledOutput != NULL) {
    LedOutputUninit(ctx->ledOutput);
  }
  if (ctx->capture != NULL) {
    AudioCaptureStop(ctx->capture);
    AudioCaptureUninit(ctx->capture);
  }
  if (ctx->postEffect != NULL) {
    PostEffectUninit(ctx->postEffect);
  }
  AnalysisPipelineUninit(&ctx->analysis);
  DrawableStateUninit(&ctx->drawableState);
  ModEngineUninit();
  free(ctx);
}

// Assign result to ptr; on NULL, cleanup and return NULL
#define INIT_OR_FAIL(ptr, expr)                                                \
  do {                                                                         \
    (ptr) = (expr);                                                            \
    if ((ptr) == NULL) {                                                       \
      AppContextUninit(ctx);                                                   \
      return NULL;                                                             \
    }                                                                          \
  } while (0)

// Evaluate bool expr; on false, cleanup and return NULL
#define CHECK_OR_FAIL(expr)                                                    \
  do {                                                                         \
    if (!(expr)) {                                                             \
      AppContextUninit(ctx);                                                   \
      return NULL;                                                             \
    }                                                                          \
  } while (0)

static AppContext *AppContextInit(int screenW, int screenH,
                                  PostEffectProgressFn onProgress,
                                  void *userData) {
  AppContext *ctx = static_cast<AppContext *>(calloc(1, sizeof(AppContext)));
  if (ctx == NULL) {
    return NULL;
  }

  INIT_OR_FAIL(ctx->postEffect,
               PostEffectInit(screenW, screenH, onProgress, userData));
  INIT_OR_FAIL(ctx->capture, AudioCaptureInit());
  CHECK_OR_FAIL(AudioCaptureStart(ctx->capture));

  // Initialize drawable system with one default waveform
  DrawableStateInit(&ctx->drawableState);
  ctx->drawableCount = 1;
  ctx->drawables[0] = Drawable{};
  ctx->drawables[0].id = 1;
  ctx->selectedDrawable = 0;
  ctx->uiVisible = true;

  CHECK_OR_FAIL(AnalysisPipelineInit(&ctx->analysis));

  // Initialize modulation system
  ModEngineInit();
  ParamRegistryInit(&ctx->postEffect->effects);
  PostEffectRegisterParams(ctx->postEffect);
  ImGuiDrawDrawablesSyncIdCounter(ctx->drawables, ctx->drawableCount);
  DrawableParamsRegister(&ctx->drawables[0]);
  ModSourcesInit(&ctx->modSources);
  for (int i = 0; i < NUM_LFOS; i++) {
    LFOStateInit(&ctx->modLFOs[i]);
    ctx->modLFOConfigs[i] = LFOConfig{};
  }
  for (int i = 0; i < NUM_MOD_BUSES; i++) {
    ModBusStateInit(&ctx->modBusStates[i]);
    ctx->modBusConfigs[i] = ModBusConfig{};
  }

  // Register LFO rate params (separate from ParamRegistryInit because configs
  // live in AppContext)
  ModEngineRegisterParam("lfo1.rate", &ctx->modLFOConfigs[0].rate, LFO_RATE_MIN,
                         LFO_RATE_MAX);
  ModEngineRegisterParam("lfo2.rate", &ctx->modLFOConfigs[1].rate, LFO_RATE_MIN,
                         LFO_RATE_MAX);
  ModEngineRegisterParam("lfo3.rate", &ctx->modLFOConfigs[2].rate, LFO_RATE_MIN,
                         LFO_RATE_MAX);
  ModEngineRegisterParam("lfo4.rate", &ctx->modLFOConfigs[3].rate, LFO_RATE_MIN,
                         LFO_RATE_MAX);
  ModEngineRegisterParam("lfo5.rate", &ctx->modLFOConfigs[4].rate, LFO_RATE_MIN,
                         LFO_RATE_MAX);
  ModEngineRegisterParam("lfo6.rate", &ctx->modLFOConfigs[5].rate, LFO_RATE_MIN,
                         LFO_RATE_MAX);
  ModEngineRegisterParam("lfo7.rate", &ctx->modLFOConfigs[6].rate, LFO_RATE_MIN,
                         LFO_RATE_MAX);
  ModEngineRegisterParam("lfo8.rate", &ctx->modLFOConfigs[7].rate, LFO_RATE_MIN,
                         LFO_RATE_MAX);

  ModEngineRegisterParam("lfo1.phaseOffset", &ctx->modLFOConfigs[0].phaseOffset,
                         -ROTATION_OFFSET_MAX, ROTATION_OFFSET_MAX);
  ModEngineRegisterParam("lfo2.phaseOffset", &ctx->modLFOConfigs[1].phaseOffset,
                         -ROTATION_OFFSET_MAX, ROTATION_OFFSET_MAX);
  ModEngineRegisterParam("lfo3.phaseOffset", &ctx->modLFOConfigs[2].phaseOffset,
                         -ROTATION_OFFSET_MAX, ROTATION_OFFSET_MAX);
  ModEngineRegisterParam("lfo4.phaseOffset", &ctx->modLFOConfigs[3].phaseOffset,
                         -ROTATION_OFFSET_MAX, ROTATION_OFFSET_MAX);
  ModEngineRegisterParam("lfo5.phaseOffset", &ctx->modLFOConfigs[4].phaseOffset,
                         -ROTATION_OFFSET_MAX, ROTATION_OFFSET_MAX);
  ModEngineRegisterParam("lfo6.phaseOffset", &ctx->modLFOConfigs[5].phaseOffset,
                         -ROTATION_OFFSET_MAX, ROTATION_OFFSET_MAX);
  ModEngineRegisterParam("lfo7.phaseOffset", &ctx->modLFOConfigs[6].phaseOffset,
                         -ROTATION_OFFSET_MAX, ROTATION_OFFSET_MAX);
  ModEngineRegisterParam("lfo8.phaseOffset", &ctx->modLFOConfigs[7].phaseOffset,
                         -ROTATION_OFFSET_MAX, ROTATION_OFFSET_MAX);

  // Register bus modulatable params
  for (int i = 0; i < NUM_MOD_BUSES; i++) {
    char paramId[64];
    const int n = i + 1;
    // NOLINTNEXTLINE(cert-err33-c) - snprintf into fixed-size paramId buffer
    snprintf(paramId, sizeof(paramId), "bus%d.attack", n);
    ModEngineRegisterParam(paramId, &ctx->modBusConfigs[i].attack, 0.001f,
                           2.0f);
    // NOLINTNEXTLINE(cert-err33-c) - snprintf into fixed-size paramId buffer
    snprintf(paramId, sizeof(paramId), "bus%d.release", n);
    ModEngineRegisterParam(paramId, &ctx->modBusConfigs[i].release, 0.01f,
                           5.0f);
    // NOLINTNEXTLINE(cert-err33-c) - snprintf into fixed-size paramId buffer
    snprintf(paramId, sizeof(paramId), "bus%d.hold", n);
    ModEngineRegisterParam(paramId, &ctx->modBusConfigs[i].hold, 0.0f, 2.0f);
    // NOLINTNEXTLINE(cert-err33-c) - snprintf into fixed-size paramId buffer
    snprintf(paramId, sizeof(paramId), "bus%d.threshold", n);
    ModEngineRegisterParam(paramId, &ctx->modBusConfigs[i].threshold, 0.0f,
                           1.0f);
    // NOLINTNEXTLINE(cert-err33-c) - snprintf into fixed-size paramId buffer
    snprintf(paramId, sizeof(paramId), "bus%d.lagTime", n);
    ModEngineRegisterParam(paramId, &ctx->modBusConfigs[i].lagTime, 0.01f,
                           5.0f);
    // NOLINTNEXTLINE(cert-err33-c) - snprintf into fixed-size paramId buffer
    snprintf(paramId, sizeof(paramId), "bus%d.riseTime", n);
    ModEngineRegisterParam(paramId, &ctx->modBusConfigs[i].riseTime, 0.01f,
                           5.0f);
    // NOLINTNEXTLINE(cert-err33-c) - snprintf into fixed-size paramId buffer
    snprintf(paramId, sizeof(paramId), "bus%d.fallTime", n);
    ModEngineRegisterParam(paramId, &ctx->modBusConfigs[i].fallTime, 0.01f,
                           5.0f);
  }

  ProfilerInit(&ctx->profiler);

  ctx->settings = AppSettings{};
  AppSettingsLoad(&ctx->settings, APP_SETTINGS_PATH);
  INIT_OR_FAIL(ctx->ledOutput, LedOutputInit(&ctx->settings.ledOutput));

  return ctx;
}

#undef INIT_OR_FAIL
#undef CHECK_OR_FAIL

// Upload normalized FFT magnitudes to GPU texture for shader sampling
static void UpdateFFTTexture(PostEffect *pe, const float *fftMagnitude) {
  if (fftMagnitude == NULL) {
    return;
  }

  float currentMax = 0.0f;
  for (int i = 0; i < FFT_BIN_COUNT; i++) {
    if (fftMagnitude[i] > currentMax) {
      currentMax = fftMagnitude[i];
    }
  }

  const float decayFactor = 0.99f;
  pe->fftMaxMagnitude = pe->fftMaxMagnitude * decayFactor;
  if (currentMax > pe->fftMaxMagnitude) {
    pe->fftMaxMagnitude = currentMax;
  }

  const float maxMag =
      (pe->fftMaxMagnitude > 0.001f) ? pe->fftMaxMagnitude : 1.0f;

  float normalizedFFT[FFT_BIN_COUNT];
  for (int i = 0; i < FFT_BIN_COUNT; i++) {
    normalizedFFT[i] = fftMagnitude[i] / maxMag;
  }

  UpdateTexture(pe->fftTexture, normalizedFFT);
}

// Visual updates run at 20Hz (sufficient for smooth display)
static void UpdateVisuals(AppContext *ctx, PostEffect *pe,
                          const float *fftMagnitude) {
  DrawableProcessWaveforms(&ctx->drawableState, ctx->analysis.audioBuffer,
                           ctx->analysis.lastFramesRead, ctx->drawables,
                           ctx->drawableCount, ctx->audio.channelMode);

  DrawableProcessSpectrum(&ctx->drawableState, ctx->analysis.fft.magnitude,
                          FFT_BIN_COUNT, ctx->drawables, ctx->drawableCount);

  UpdateFFTTexture(pe, fftMagnitude);
}

static void OnLoadingProgress(float progress, void *userData) {
  (void)userData;
  DrawLoadingFrame(progress);
}

int main(void) {
  SetConfigFlags(FLAG_WINDOW_RESIZABLE);
  InitWindow(1920, 1080, "AudioJones");
  SetTargetFPS(60);

  // Two-stage rlImGui init for custom font loading
  rlImGuiBeginInitImGui();
  ImGuiIO &io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  io.IniFilename = NULL; // disable auto-save; load committed default below

  // Load Roboto font for modern, clean typography
  io.Fonts->AddFontFromFileTTF("fonts/Roboto-Medium.ttf", 15.0f);
  rlImGuiEndInitImGui();
  ImGui::LoadIniSettingsFromDisk("audiojones_layout.ini");

  ImGuiApplyNeonTheme();

  // Initial black frame to eliminate white flash
  BeginDrawing();
  ClearBackground(BLACK);
  EndDrawing();

  AppContext *ctx = AppContextInit(1920, 1080, OnLoadingProgress, NULL);
  if (ctx == NULL) {
    CloseWindow();
    return -1;
  }

  DrawLoadingFrame(1.0f);

  const float updateInterval = 1.0f / 20.0f;

  while (!WindowShouldClose()) {
    const float deltaTime = GetFrameTime();
    ctx->updateAccumulator += deltaTime;

    if (IsWindowResized()) {
      const int newWidth = GetScreenWidth();
      const int newHeight = GetScreenHeight();
      PostEffectResize(ctx->postEffect, newWidth, newHeight);
    }

    if (IsKeyPressed(KEY_TAB) && !io.WantCaptureKeyboard) {
      ctx->uiVisible = !ctx->uiVisible;
    }

    // Audio analysis every frame for accurate beat detection
    AnalysisPipelineProcess(&ctx->analysis, ctx->capture, deltaTime);

    // Waveform history for ripple tank - 60fps for smoother gradients
    AnalysisPipelineUpdateWaveformHistory(&ctx->analysis);

    // Update modulation sources and apply routes
    float lfoOutputs[NUM_LFOS];
    for (int i = 0; i < NUM_LFOS; i++) {
      lfoOutputs[i] =
          LFOProcess(&ctx->modLFOs[i], &ctx->modLFOConfigs[i], deltaTime);
    }
    ModSourcesUpdate(&ctx->modSources, &ctx->analysis.bands,
                     &ctx->analysis.beat, &ctx->analysis.features, lfoOutputs);
    ModBusEvaluate(ctx->modBusStates, ctx->modBusConfigs, &ctx->modSources,
                   deltaTime);
    ModEngineUpdate(deltaTime, &ctx->modSources);

    // Accumulate rotation speeds every frame
    DrawableTickRotations(ctx->drawables, ctx->drawableCount, deltaTime);

    // Visual updates at 20Hz (sufficient for smooth display)
    if (ctx->updateAccumulator >= updateInterval) {
      UpdateVisuals(ctx, ctx->postEffect, ctx->analysis.fft.magnitude);
      ctx->updateAccumulator = 0.0f;
    }

    const int screenW = ctx->postEffect->screenWidth;
    const int screenH = ctx->postEffect->screenHeight;
    RenderContext renderCtx = {
        .screenW = screenW,
        .screenH = screenH,
        .centerX = screenW / 2,
        .centerY = screenH / 2,
        .minDim = (float)(screenW < screenH ? screenW : screenH),
        .accumTexture = ctx->postEffect->outputTexture.texture,
        .postEffect = ctx->postEffect};

    RenderPipelineExecute(
        ctx->postEffect, &ctx->drawableState, ctx->drawables,
        ctx->drawableCount, &renderCtx, deltaTime, ctx->analysis.fft.magnitude,
        ctx->analysis.waveformHistory, ctx->analysis.waveformWriteIndex,
        &ctx->profiler, ctx->ledOutput);

    AppConfigs configs = {.drawables = ctx->drawables,
                          .drawableCount = &ctx->drawableCount,
                          .selectedDrawable = &ctx->selectedDrawable,
                          .effects = &ctx->postEffect->effects,
                          .audio = &ctx->audio,
                          .beat = &ctx->analysis.beat,
                          .bandEnergies = &ctx->analysis.bands,
                          .lfos = ctx->modLFOConfigs,
                          .modBuses = ctx->modBusConfigs,
                          .postEffect = ctx->postEffect};

    if (!io.WantCaptureKeyboard) {
      if (IsKeyPressed(KEY_LEFT)) {
        ImGuiPlaylistAdvance(-1, &configs);
      }
      if (IsKeyPressed(KEY_RIGHT)) {
        ImGuiPlaylistAdvance(+1, &configs);
      }
    }

    if (ctx->uiVisible) {
      rlImGuiBegin();
      ImGuiDrawDockspace();
      ImGuiDrawEffectsPanel(&ctx->postEffect->effects, &ctx->modSources);
      ImGuiDrawDrawablesPanel(ctx->drawables, &ctx->drawableCount,
                              &ctx->selectedDrawable, &ctx->modSources);
      ImGuiDrawAudioPanel(&ctx->audio);
      ImGuiDrawAnalysisPanel(&ctx->analysis.beat, &ctx->analysis.bands,
                             &ctx->analysis.features, &ctx->profiler);
      ImGuiDrawLFOPanel(ctx->modLFOConfigs, ctx->modLFOs, &ctx->modSources);
      ImGuiDrawBusPanel(ctx->modBusConfigs, ctx->modBusStates,
                        &ctx->modSources);
      if (ImGuiDrawLedPanel(&ctx->settings.ledOutput, ctx->ledOutput)) {
        AppSettingsSave(&ctx->settings, APP_SETTINGS_PATH);
      }
      ImGuiDrawPresetPanel(&configs);
      rlImGuiEnd();
    } else {
      DrawText("[Tab] Show UI", 10, 10, 16, GRAY);
    }
    EndDrawing();
  }

  rlImGuiShutdown();
  AppContextUninit(ctx);
  CloseWindow();
  return 0;
}
