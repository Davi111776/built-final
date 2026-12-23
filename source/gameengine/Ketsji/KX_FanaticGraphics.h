/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

/** \file
 * Eevee para jogos: perfis de qualidade, contador de FPS, limite de luzes e
 * sombras e filtros de contorno, god rays e flare.
 * Nada é gravado no .blend: tudo é restaurado ao trocar de cena ou parar.
 */

#include <chrono>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "FR_Metrics.h"
#include "FUI_UI.h"

class KX_Scene;
class KX_LightObject;
struct Main;
struct Scene;
struct Light;
struct Image;
struct GPUTexture;

class KX_FanaticGraphics {
 public:
  ~KX_FanaticGraphics() { release(); }

  /** Cria a tela "Settings" e o texto de FPS; lê a escolha salva em `prefs_file`. */
  void setup(fanatic::ui::UIManager &ui, const std::string &prefs_file, Main *bmain);
  /** Eventos "gfx:low|medium|high|fps". true = tratado. */
  bool handle_event(const std::string &ev);
  void bind(KX_Scene *scene);
  void update(float dt);
  /** Restaura a cena atual (ela ainda precisa existir). */
  void release();
  /** A cena já foi destruída por fora: restaura só os dados do Blender. */
  void forget_scene();

 private:
  enum Profile { Low = 0, Medium = 1, High = 2 };
  struct Original {
    int flag, taa, samples_per_frame, cube, cascade, vol_tile, vol_samples;
  };
  void apply_profile();
  void apply_texture_profile();
  void restore_texture_profile();
  void update_lights();
  void update_filters();
  void restore_lights();
  void refresh_menu();
  void save_prefs() const;

  fanatic::ui::UIManager *ui_ = nullptr;
  std::string prefs_file_;
  KX_Scene *scene_ = nullptr;
  Main *bmain_ = nullptr;
  Scene *data_ = nullptr;
  Original original_{};
  Profile profile_ = High;
  bool show_fps_ = false;

  std::set<KX_LightObject *> hidden_;
  std::map<Light *, int> light_modes_;
  float light_timer_ = 0.0f;
  struct TextureOverride {
    Image *image;
    int eye;
    int mip_start;
    GPUTexture *original;
    GPUTexture *view;
  };
  std::vector<TextureOverride> texture_overrides_;
  std::set<Image *> logged_texture_view_failures_;
  float texture_timer_ = 0.0f;

  fanatic::renderer::FrameTimeStats frames_{120};
  std::chrono::steady_clock::time_point last_{};
  float text_timer_ = 0.0f;
};
