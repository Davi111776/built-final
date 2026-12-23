/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "FUI_Presets.h"

namespace fanatic::ui {

static Widget *make_text(Widget *p, const std::string &n, const std::string &t, Vec2 a, Vec2 pivot, Vec2 pos, Vec2 size,
                         float fs, TextAlign al = TextAlign::Center)
{
  Widget *w = p->add(WidgetType::Text, n);
  w->text = t;
  w->font_size = fs;
  w->align = al;
  w->set_fixed(a, pivot, pos, size);
  return w;
}
static Widget *make_button(Widget *p, const std::string &n, const std::string &t, const std::string &ev, Vec2 a,
                           Vec2 pivot, Vec2 pos, Vec2 size)
{
  Widget *w = p->add(WidgetType::Button, n);
  w->text = t;
  w->click_event = ev;
  w->set_fixed(a, pivot, pos, size);
  return w;
}

void build_hud(UIManager &ui)
{
  Screen *s = ui.create_screen("HUD", 0, false, false);
  if (!s) return;
  Widget *r = s->root.get();
  r->add(WidgetType::Crosshair, "Crosshair");

  Widget *hb = r->add(WidgetType::ProgressBar, "HealthBar");
  hb->set_fixed({0, 1}, {0, 1}, {24, -48}, {260, 18});
  hb->visible = false;
  Widget *sb = r->add(WidgetType::ProgressBar, "StaminaBar");
  sb->set_fixed({0, 1}, {0, 1}, {24, -24}, {260, 10});
  sb->color = {0.95f, 0.8f, 0.2f, 1};
  make_text(r, "AmmoText", "", {1, 1}, {1, 1}, {-24, -24}, {200, 36}, 32, TextAlign::Right);
  make_text(r, "CoinsText", "", {0, 0}, {0, 0}, {24, 24}, {200, 28}, 24, TextAlign::Left);
  make_text(r, "ScoreText", "", {1, 0}, {1, 0}, {-24, 24}, {240, 28}, 24, TextAlign::Right);
  r->find("AmmoText")->visible = false;
  r->find("CoinsText")->visible = false;
  r->find("ScoreText")->visible = false;
  Widget *ip = make_text(r, "InteractPrompt", "", {0.5f, 0.75f}, {0.5f, 0.5f}, {0, 0}, {420, 32}, 26);
  ip->bg = {0, 0, 0, 0.45f};

  ui.bind_fill("HUD", "HealthBar", "Health", 0, 100);
  ui.bind_color_below("HUD", "HealthBar", "Health", 25, {1.0f, 0.1f, 0.1f, 1});
  ui.bind_fill("HUD", "StaminaBar", "Stamina", 0, 100);
  ui.bind_text("HUD", "AmmoText", {"Ammo", "MagSize"}, "{0} / {1}");
  ui.bind_text("HUD", "CoinsText", {"Coins"}, "Moedas: {0}");
  ui.bind_text("HUD", "ScoreText", {"Score"}, "Pontos: {0}");
  ui.bind_text("HUD", "InteractPrompt", {"Interact.Prompt"}, "{0}");
  ui.bind_visible("HUD", "InteractPrompt", "Interact.Prompt");
  r->find("InteractPrompt")->visible = ui.vars.get("Interact.Prompt").truthy();
}

static Screen *menu_base(UIManager &ui, const std::string &name, int layer, const std::string &title, float bgalpha)
{
  Screen *s = ui.create_screen(name, layer, true, true);
  if (!s) return nullptr;
  Widget *bg = s->root->add(WidgetType::Panel, "Background");
  bg->set_stretch(0, 0, 0, 0);
  bg->bg = {0.04f, 0.04f, 0.07f, bgalpha};
  make_text(s->root.get(), "Title", title, {0.5f, 0}, {0.5f, 0}, {0, 70}, {800, 64}, 56);
  return s;
}

void build_main_menu(UIManager &ui, const std::string &title, const std::string &play_event)
{
  Screen *s = menu_base(ui, "MainMenu", 10, title, 1.0f);
  if (!s) return;
  Widget *r = s->root.get();
  const Vec2 sz{320, 52};
  make_button(r, "Play", "Jogar", play_event, {0.5f, 0.5f}, {0.5f, 0.5f}, {0, -60}, sz);
  make_button(r, "Settings", "Configurações", "goto:Settings", {0.5f, 0.5f}, {0.5f, 0.5f}, {0, 6}, sz);
  make_button(r, "Credits", "Créditos", "goto:Credits", {0.5f, 0.5f}, {0.5f, 0.5f}, {0, 72}, sz);
  make_button(r, "Exit", "Sair", "game:exit", {0.5f, 0.5f}, {0.5f, 0.5f}, {0, 138}, sz);
}

void build_pause_menu(UIManager &ui)
{
  Screen *s = menu_base(ui, "Pause", 20, "Pausado", 0.6f);
  if (!s) return;
  Widget *r = s->root.get();
  const Vec2 sz{320, 52};
  make_button(r, "Resume", "Continuar", "game:resume", {0.5f, 0.5f}, {0.5f, 0.5f}, {0, -60}, sz);
  make_button(r, "EditHUD", "Editar HUD", "goto:HUDEditor", {0.5f, 0.5f}, {0.5f, 0.5f}, {0, 6}, sz);
  make_button(r, "Settings", "Configurações", "goto:Settings", {0.5f, 0.5f}, {0.5f, 0.5f}, {0, 72}, sz);
  make_button(r, "MainMenu", "Menu principal", "scene:MainMenu", {0.5f, 0.5f}, {0.5f, 0.5f}, {0, 138}, sz);
  make_button(r, "Exit", "Sair do jogo", "game:exit", {0.5f, 0.5f}, {0.5f, 0.5f}, {0, 204}, sz);
}

void build_hud_editor(UIManager &ui)
{
  Screen *s = ui.create_screen("HUDEditor", 25, true, true);
  if (!s) return;
  Widget *r = s->root.get();
  Widget *bar = r->add(WidgetType::Panel, "Toolbar");
  bar->set_fixed({0.5f, 0}, {0.5f, 0}, {0, 0}, {1280, 230});
  bar->bg = {0.03f, 0.04f, 0.07f, 0.9f};
  make_text(r, "Title", "Editor do HUD", {0.5f, 0}, {0.5f, 0}, {0, 12}, {500, 36}, 28);
  make_text(r,
            "Help",
            "Arraste os elementos para posicionar. Adicione abaixo; ajuste detalhes no arquivo fanatic_hud.layout.",
            {0.5f, 0},
            {0.5f, 0},
            {0, 48},
            {1100, 28},
            18);

  const struct {
    const char *name;
    const char *label;
  } types[] = {{"Panel", "Painel"},
               {"Text", "Texto"},
               {"Image", "Imagem"},
               {"Button", "Botao"},
               {"ProgressBar", "Barra"},
               {"Crosshair", "Mira"},
               {"Toggle", "Alternador"},
               {"Slider", "Controle"}};
  const float step = 136.0f;
  for (int i = 0; i < 8; i++) {
    make_button(r,
                std::string("Add_") + types[i].name,
                types[i].label,
                "",
                {0.5f, 0},
                {0.5f, 0},
                {(i - 3.5f) * step, 88},
                {126, 42});
  }
  make_button(r, "ToggleSelected", "Mostrar/ocultar", "", {0.5f, 0}, {0.5f, 0}, {-360, 150}, {200, 44});
  make_button(r, "DeleteSelected", "Excluir", "", {0.5f, 0}, {0.5f, 0}, {-120, 150}, {200, 44});
  make_button(r, "SaveLayout", "Salvar layout", "", {0.5f, 0}, {0.5f, 0}, {120, 150}, {200, 44});
  make_button(r, "Back", "Voltar", "back", {0.5f, 0}, {0.5f, 0}, {360, 150}, {200, 44});
  make_text(r, "Selection", "Selecionado: nenhum", {0.5f, 0}, {0.5f, 0}, {0, 202}, {900, 28}, 18);
}

void build_credits(UIManager &ui, const std::string &text)
{
  Screen *s = menu_base(ui, "Credits", 30, "Créditos", 1.0f);
  if (!s) return;
  make_text(s->root.get(), "Body", text, {0.5f, 0.5f}, {0.5f, 0.5f}, {0, 0}, {900, 300}, 26);
  make_button(s->root.get(), "Back", "Voltar", "back", {0.5f, 1}, {0.5f, 1}, {0, -40}, {240, 48});
}

void build_loading_screen(UIManager &ui, const runtime::LoadingScreenConfig &cfg)
{
  Screen *s = ui.create_screen("Loading", 100, true, false);
  if (!s) return;
  Widget *r = s->root.get();
  s->use_safe_area = false;
  Widget *bg = r->add(WidgetType::Panel, "Background");
  bg->set_stretch(0, 0, 0, 0);
  bg->bg = {0, 0, 0, 1};
  if (!cfg.image.empty()) {
    Widget *im = r->add(WidgetType::Image, "Image");
    im->set_stretch(0, 0, 0, 0);
    im->image = cfg.image;
  }
  make_text(r, "Label", cfg.text, {0.5f, 0.5f}, {0.5f, 0.5f}, {0, -20}, {600, 40}, 32);
  make_text(r, "Tip", "", {0.5f, 1}, {0.5f, 1}, {0, -40}, {900, 30}, 20);
  if (cfg.progress == runtime::ProgressStyle::Bar) {
    Widget *b = r->add(WidgetType::ProgressBar, "Bar");
    b->set_fixed({0.5f, 0.5f}, {0.5f, 0.5f}, {0, 40}, {500, 12});
    b->color = {0.9f, 0.9f, 0.95f, 1};
    ui.bind_fill("Loading", "Bar", "Loading.Progress", 0, 1);
  }
  ui.bind_text("Loading", "Label", {"Loading.Text"}, "{0}");
  ui.bind_text("Loading", "Tip", {"Loading.Tip"}, "{0}");
}

/* --------------------------------------------------------------- Settings */

void build_settings_menu(UIManager &ui, SettingsStore &st, runtime::AudioSystem *audio)
{
  Screen *s = menu_base(ui, "Settings", 40, "Configurações", 1.0f);
  if (!s) return;
  Widget *r = s->root.get();
  const char *labels[6] = {"Geral", "Música", "Efeitos", "Ambiente", "Vozes", "Interface"};
  float y = 150;
  auto slider = [&](const std::string &n, const std::string &label, float x, float lo, float hi, float v, const std::string &var) {
    make_text(r, n + "_L", label, {0.5f, 0}, {0, 0.5f}, {x, y + 20}, {120, 30}, 22, TextAlign::Left);
    Widget *w = r->add(WidgetType::Slider, n);
    w->set_fixed({0.5f, 0}, {0, 0}, {x + 130, y}, {240, 40});
    w->min_value = lo; w->max_value = hi; w->value = v;
    ui.vars.set(var, v);
    ui.bind_value("Settings", n, var);
    y += 48;
  };
  for (int i = 0; i < 6; i++) {
    slider(std::string("Vol_") + kVolumeGroups[i], labels[i], -520, 0, 1, st.data.volume[i], std::string("Settings.Volume.") + kVolumeGroups[i]);
    s->var_tokens.push_back(ui.vars.subscribe(std::string("Settings.Volume.") + kVolumeGroups[i], [&st, &ui, audio, i](const Value &v) {
      st.data.volume[i] = (float)v.n;
      st.apply(audio, &ui);
    }));
  }
  slider("UIScale", "Tam. UI", -520, 0.5f, 2.0f, st.data.ui_scale, "Settings.UIScale");
  s->var_tokens.push_back(ui.vars.subscribe("Settings.UIScale", [&st, &ui, audio](const Value &v) {
    st.data.ui_scale = (float)v.n;
    st.apply(audio, &ui);
  }));
  slider("MouseSens", "Mouse", -520, 0.1f, 3.0f, st.data.mouse_sens, "Settings.MouseSens");
  s->var_tokens.push_back(ui.vars.subscribe("Settings.MouseSens", [&st](const Value &v) { st.data.mouse_sens = (float)v.n; }));

  y = 150;
  struct T { const char *n, *label; bool *flag; };
  T toggles[] = {{"Fullscreen", "Tela cheia", &st.data.fullscreen}, {"VSync", "VSync", &st.data.vsync},
                 {"Subtitles", "Legendas", &st.data.subtitles}, {"HighContrast", "Alto contraste", &st.data.high_contrast},
                 {"ReduceMotion", "Reduzir movimento", &st.data.reduce_motion}, {"InvertY", "Inverter eixo Y", &st.data.invert_y}};
  for (T &t : toggles) {
    Widget *w = r->add(WidgetType::Toggle, t.n);
    w->text = t.label;
    w->checked = *t.flag;
    w->font_size = 22;
    w->set_fixed({0.5f, 0}, {0, 0}, {40, y}, {360, 40});
    const std::string var = std::string("Settings.") + t.n;
    ui.vars.set(var, *t.flag ? 1 : 0);
    ui.bind_value("Settings", t.n, var);
    bool *flag = t.flag;
    s->var_tokens.push_back(ui.vars.subscribe(var, [flag, &st, &ui, audio](const Value &v) {
      *flag = v.truthy();
      st.apply(audio, &ui);
    }));
    y += 48;
  }
  Widget *q = make_button(r, "Quality", std::string("Qualidade: ") + kQualityNames[st.data.quality], "", {0.5f, 0}, {0, 0}, {40, y}, {360, 44});
  q->on_click = [&st, &ui, audio](Widget &w) {
    st.data.quality = (st.data.quality + 1) % 4;
    w.text = std::string("Qualidade: ") + kQualityNames[st.data.quality];
    st.apply(audio, &ui);
  };
  y += 52;
  Widget *res = make_button(r, "Resolution", "Resolução: " + std::to_string(st.data.res_w) + "x" + std::to_string(st.data.res_h), "", {0.5f, 0}, {0, 0}, {40, y}, {360, 44});
  res->on_click = [&st, &ui, audio](Widget &w) {
    const auto &list = standard_resolutions();
    size_t i = 0;
    for (size_t k = 0; k < list.size(); k++) if (list[k].w == st.data.res_w && list[k].h == st.data.res_h) i = k + 1;
    const Resolution n = list[i % list.size()];
    st.data.res_w = n.w; st.data.res_h = n.h;
    w.text = "Resolução: " + std::to_string(n.w) + "x" + std::to_string(n.h);
    st.apply(audio, &ui);
  };
  make_button(r, "Controls", "Controles", "goto:Controls", {0.5f, 1}, {0.5f, 1}, {-130, -40}, {240, 48});
  make_button(r, "Back", "Voltar", "back", {0.5f, 1}, {0.5f, 1}, {130, -40}, {240, 48});
  st.apply(audio, &ui);
}

std::string describe_binding(const runtime::Binding &b)
{
  using runtime::Device;
  const int c = b.code;
  switch (b.device) {
    case Device::Key:
      if (c == 13) return "Enter";
      if (c == 27) return "Esc";
      if (c == 32) return "Espaço";
      if (c >= 1001 && c <= 1004) { static const char *a[] = {"Seta ↑", "Seta ↓", "Seta ←", "Seta →"}; return a[c - 1001]; }
      if (c >= 33 && c < 127) return std::string(1, (char)c);
      return "Tecla " + std::to_string(c);
    case Device::MouseButton: return "Mouse " + std::to_string(c);
    case Device::MouseAxis: return std::string("Mouse ") + (c == 0 ? "X" : "Y");
    case Device::GamepadButton: return "Pad " + std::to_string(c);
    default: return "Eixo " + std::to_string(c);
  }
}

static std::string control_label(const runtime::InputManager &in, const std::string &a)
{
  const auto *b = in.bindings(a);
  std::string s = a + ": ";
  if (!b || b->empty()) return s + "—";
  for (size_t i = 0; i < b->size(); i++) s += (i ? " / " : "") + describe_binding((*b)[i]);
  return s;
}

void build_controls_menu(UIManager &ui, runtime::InputManager &input, const std::vector<std::string> &actions)
{
  Screen *s = menu_base(ui, "Controls", 50, "Controles", 1.0f);
  if (!s) return;
  float y = 140;
  for (const std::string &a : actions) {
    Widget *b = make_button(s->root.get(), "Rebind_" + a, control_label(input, a), "", {0.5f, 0}, {0.5f, 0}, {0, y}, {520, 42});
    b->font_size = 22;
    b->on_click = [&input, a](Widget &w) {
      if (input.begin_rebind(a)) w.text = a + ": pressione uma tecla...";
    };
    y += 48;
  }
  make_button(s->root.get(), "Back", "Voltar", "back", {0.5f, 1}, {0.5f, 1}, {0, -40}, {240, 48});
}

void update_controls_labels(UIManager &ui, const runtime::InputManager &input, const std::vector<std::string> &actions)
{
  Screen *s = ui.screen("Controls");
  if (!s || !s->visible || input.rebinding()) return;
  for (const std::string &a : actions) {
    if (Widget *w = s->root->find("Rebind_" + a)) w->text = control_label(input, a);
  }
}

/* -------------------------------------------------------------------- Glue */

UIRuntimeGlue::UIRuntimeGlue(UIManager &ui, runtime::Runtime &rt) : ui_(ui), rt_(rt)
{
  UIManager::define_ui_actions(rt_.input);
  ui_.emit = [this](const std::string &ev) {
    if (ev.rfind("scene:", 0) == 0) {
      std::string name = ev.substr(6), spawn;
      const size_t at = name.find('@');
      if (at != std::string::npos) { spawn = name.substr(at + 1); name = name.substr(0, at); }
      rt_.scenes.request_transition(name, spawn, true);
    }
    else if (ev == "game:resume" || ev == "ui:cancel:Pause") {
      rt_.resume();
    }
    else if (ev == "game:exit") {
      if (on_exit) on_exit();
    }
    else {
      rt_.emit(ev);
    }
  };
  last_scene_ = rt_.scenes.current_scene();
  if (!last_scene_.empty()) on_scene_changed(last_scene_);
}

void UIRuntimeGlue::on_scene_changed(const std::string &name)
{
  ui_.close_menus();
  ui_.hide("Pause");
  if (name == "MainMenu") {
    ui_.hide("HUD");
    ui_.goto_screen("MainMenu");
  }
  else {
    ui_.hide("MainMenu");
    if (!hud_hidden_by_cutscene_) ui_.show("HUD");
  }
}

void UIRuntimeGlue::update(float dt)
{
  bool opened_pause = false;
  const std::string cur = rt_.scenes.current_scene();
  if (cur != last_scene_) {
    last_scene_ = cur;
    on_scene_changed(cur);
  }
  /* Pause */
  /* Submenus abertos a partir da pausa não podem ser cobertos por ela. */
  const bool submenu = ui_.is_visible("SaveSlots") || ui_.is_visible("LoadSlots") ||
                       ui_.is_visible("Settings") || ui_.is_visible("Controls") ||
                       ui_.is_visible("HUDEditor");
  if (rt_.state() == runtime::RuntimeState::Paused && !ui_.is_visible("Pause") && !submenu &&
      ui_.screen("Pause")) {
    ui_.goto_screen("Pause");
    opened_pause = true;
    pause_menus_ = true;
  }
  else if (rt_.state() == runtime::RuntimeState::Running &&
           (ui_.is_visible("Pause") || (pause_menus_ && submenu))) {
    ui_.close_menus();
    ui_.hide("Pause");
  }
  if (rt_.state() == runtime::RuntimeState::Running) {
    pause_menus_ = false; /* menus abertos fora da pausa não são tocados */
  }
  /* HUD x cutscene */
  const bool cs = rt_.cutscenes.playing();
  if (cs != hud_hidden_by_cutscene_) {
    hud_hidden_by_cutscene_ = cs;
    if (cs) ui_.hide("HUD");
    else if (cur != "MainMenu") ui_.show("HUD");
  }
  /* Loading */
  const runtime::LoadingScreenState &ls = rt_.scenes.loading_state();
  if (ls.visible) {
    ui_.vars.set("Loading.Progress", ls.progress);
    ui_.vars.set_text("Loading.Text", ls.text);
    ui_.vars.set_text("Loading.Tip", ls.tip);
    if (Screen *s = ui_.screen("Loading")) {
      s->root->alpha = ls.alpha;
      if (!s->visible) ui_.show("Loading");
    }
  }
  else if (ui_.is_visible("Loading")) {
    ui_.hide("Loading");
  }
  if (!actions_.empty()) update_controls_labels(ui_, rt_.input, actions_);
  if (!opened_pause && !ui_.is_visible("Loading")) ui_.process_input(rt_.input);
  ui_.update(dt);
}

}  // namespace fanatic::ui
