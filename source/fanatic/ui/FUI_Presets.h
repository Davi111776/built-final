/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

/** \file
 * Telas prontas (HUD, MainMenu, Pause, Settings, Controls, Loading, Credits) e a
 * ligação UI <-> Runtime. Todas são pontos de partida EDITÁVEIS: o desenvolvedor
 * pode alterar, trocar ou excluir qualquer uma (inclusive a cena MainMenu).
 *
 * Variáveis do HUD padrão (VarStore): Health, Stamina (0..100), Ammo, MagSize,
 * Coins, Score, Interact.Prompt (texto; vazio esconde).
 */

#include <string>
#include <vector>

#include "FRT_Runtime.h"
#include "FUI_Settings.h"

namespace fanatic::ui {

void build_hud(UIManager &ui);
void build_main_menu(UIManager &ui, const std::string &title, const std::string &play_event = "scene:Gameplay");
void build_pause_menu(UIManager &ui);
void build_hud_editor(UIManager &ui);
void build_credits(UIManager &ui, const std::string &text);
void build_loading_screen(UIManager &ui, const runtime::LoadingScreenConfig &cfg);
/** Sliders/toggles ligados às variáveis "Settings.*" e ao SettingsStore. */
void build_settings_menu(UIManager &ui, SettingsStore &settings, runtime::AudioSystem *audio);
/** Uma linha por ação; clicar inicia a reconfiguração no InputManager. */
void build_controls_menu(UIManager &ui, runtime::InputManager &input, const std::vector<std::string> &actions);
void update_controls_labels(UIManager &ui, const runtime::InputManager &input, const std::vector<std::string> &actions);
std::string describe_binding(const runtime::Binding &b);

/**
 * Liga a UI ao Runtime: eventos "scene:X[@spawn]", "game:resume", "game:exit",
 * "ui:cancel:Pause"; mostra/esconde Pause conforme o estado do runtime; HUD some em
 * cutscenes e no MainMenu; exibe a tela "Loading" com o estado de SceneManager.
 */
class UIRuntimeGlue {
 public:
  UIRuntimeGlue(UIManager &ui, runtime::Runtime &rt);
  void set_rebindable_actions(const std::vector<std::string> &a) { actions_ = a; }
  /** Depois de `Runtime::tick` (que processa o input do quadro). */
  void update(float dt);
  std::function<void()> on_exit;

 private:
  void on_scene_changed(const std::string &name);
  UIManager &ui_;
  runtime::Runtime &rt_;
  std::vector<std::string> actions_;
  std::string last_scene_;
  bool hud_hidden_by_cutscene_ = false;
  /* A pausa abriu menus (ela ou seus submenus): só estes são fechados ao retomar. */
  bool pause_menus_ = false;
};

}  // namespace fanatic::ui
