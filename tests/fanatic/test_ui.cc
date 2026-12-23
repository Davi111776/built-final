// Testes do Fanatic UI (Módulo 5).
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <thread>

#include "FUI_Presets.h"

using namespace fanatic::ui;
namespace rt = fanatic::runtime;

static int g_fail = 0, g_n = 0;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; std::printf("FALHOU %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
static bool near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) <= e; }

static Widget *W(UIManager &ui, const char *s, const char *w) { return ui.screen(s)->root->find(w); }

static void test_bindings_layout()
{
  UIManager ui;
  ui.set_screen_size(1280, 720);
  build_hud(ui);
  build_hud_editor(ui);
  CHECK(W(ui, "HUDEditor", "Add_Text") != nullptr);
  CHECK(W(ui, "HUDEditor", "SaveLayout") != nullptr);
  ui.show("HUD");
  CHECK(!W(ui, "HUD", "HealthBar")->visible);
  CHECK(!W(ui, "HUD", "AmmoText")->visible && !W(ui, "HUD", "CoinsText")->visible &&
        !W(ui, "HUD", "ScoreText")->visible);
  CHECK(W(ui, "HUD", "StaminaBar")->visible && W(ui, "HUD", "Crosshair")->visible);
  int hits = 0;
  ui.vars.subscribe("Health", [&](const Value &) { hits++; });
  ui.vars.set("Health", 80);
  ui.vars.set("Health", 80); /* igual: sem notificação */
  CHECK(hits == 1);
  ui.update(1.0f);
  CHECK(near(W(ui, "HUD", "HealthBar")->fill, 0.8f));
  ui.vars.set("Health", 10);
  ui.update(1.0f);
  CHECK(W(ui, "HUD", "HealthBar")->color.g < 0.2f && near(W(ui, "HUD", "HealthBar")->fill, 0.1f)); /* vermelho */
  ui.vars.set("Ammo", 7);
  ui.vars.set("MagSize", 30);
  CHECK(W(ui, "HUD", "AmmoText")->text == "7 / 30");
  CHECK(!W(ui, "HUD", "InteractPrompt")->visible);
  ui.vars.set_text("Interact.Prompt", "[E] Abrir");
  CHECK(W(ui, "HUD", "InteractPrompt")->visible && W(ui, "HUD", "InteractPrompt")->text == "[E] Abrir");

  /* Escala por resolução + área segura. */
  ui.update(0.0f);
  const Rect r720 = W(ui, "HUD", "HealthBar")->rect;
  ui.set_screen_size(2560, 1440);
  ui.update(0.0f);
  const Rect r1440 = W(ui, "HUD", "HealthBar")->rect;
  CHECK(near(r1440.w, r720.w * 2) && near(r1440.h, r720.h * 2)); /* mesma proporção */
  CHECK(near(r1440.y + r1440.h, 1440 - 48 * 2, 1.0f)); /* ancorada embaixo, margem escalada */
  ui.set_safe_area({100, 0, 2360, 1440});
  ui.update(0.0f);
  CHECK(W(ui, "HUD", "CoinsText")->rect.x >= 100);
  ui.set_user_scale(1.5f);
  ui.update(0.0f);
  CHECK(W(ui, "HUD", "HealthBar")->rect.w > r1440.w * 1.4f);
  ui.set_user_scale(1.0f);

  const size_t bindings_before_delete = ui.vars.subscriber_count();
  CHECK(ui.remove_widget("HUD", "HealthBar"));
  CHECK(ui.vars.subscriber_count() == bindings_before_delete - 2);
  ui.vars.set("Health", 5);

  /* Remover a tela solta as assinaturas (sem vazamento). */
  const size_t before = ui.vars.subscriber_count();
  ui.remove_screen("HUD");
  CHECK(ui.vars.subscriber_count() < before);
  ui.vars.set("Health", 5); /* não deve quebrar */
}

static void test_menu_input()
{
  UIManager ui;
  ui.set_screen_size(1280, 720);
  std::vector<std::string> ev;
  ui.emit = [&](const std::string &e) { ev.push_back(e); };
  build_main_menu(ui, "TESTE");
  SettingsStore st;
  build_settings_menu(ui, st, nullptr);
  build_credits(ui, "feito por Davi");
  ui.goto_screen("MainMenu");
  ui.update(0.0f);
  CHECK(ui.focused() && ui.focused()->name == "Play");
  ui.navigate(Dir::Down);
  CHECK(ui.focused()->name == "Settings");
  ui.navigate(Dir::Down); ui.navigate(Dir::Down);
  CHECK(ui.focused()->name == "Exit");
  ui.navigate(Dir::Down);
  CHECK(ui.focused()->name == "Exit"); /* sem vizinho: fica */
  ui.navigate(Dir::Up); ui.navigate(Dir::Up); ui.navigate(Dir::Up);
  CHECK(ui.focused()->name == "Play");
  ui.accept();
  CHECK(!ev.empty() && ev.back() == "scene:Gameplay");
  ui.navigate(Dir::Down);
  ui.accept(); /* Settings */
  CHECK(ui.is_visible("Settings") && !ui.is_visible("MainMenu") && ui.menu_depth() == 2);
  ui.cancel();
  CHECK(ui.is_visible("MainMenu") && !ui.is_visible("Settings"));
  ui.cancel(); /* pilha com 1: vira evento */
  CHECK(ev.back() == "ui:cancel:MainMenu");

  /* Mouse/touch: clique só vale se soltar sobre o mesmo botão. */
  ui.update(0.0f);
  const Vec2 c = W(ui, "MainMenu", "Exit")->rect.center();
  ev.clear();
  ui.pointer_down(c);
  ui.pointer_up({c.x + 900, c.y});
  CHECK(ev.empty());
  ui.pointer_down(c);
  ui.pointer_up(c);
  CHECK(!ev.empty() && ev.back() == "game:exit");

  /* Slider arrastado + toggle (duas vias com variável e SettingsStore). */
  ui.goto_screen("Settings");
  ui.update(0.0f);
  Widget *sl = W(ui, "Settings", "Vol_music");
  const Rect r = sl->rect;
  ui.pointer_down({r.x + r.w * 0.25f, r.y + r.h / 2});
  ui.pointer_move({r.x + r.w * 0.5f, r.y + r.h / 2});
  ui.pointer_up({r.x + r.w * 0.5f, r.y + r.h / 2});
  CHECK(near(st.data.volume[1], 0.5f, 0.02f) && near((float)ui.vars.number("Settings.Volume.music"), 0.5f, 0.02f));
  Widget *tg = W(ui, "Settings", "HighContrast");
  const Vec2 tc = tg->rect.center();
  ui.pointer_down(tc);
  ui.pointer_up(tc);
  CHECK(st.data.high_contrast && tg->checked);
  ui.vars.set("Settings.HighContrast", 0); /* variável → widget */
  CHECK(!tg->checked && !st.data.high_contrast);
  /* Slider por teclado/gamepad. */
  ui.focus(sl);
  const float before = sl->value;
  ui.navigate(Dir::Right);
  CHECK(sl->value > before);
}

static void test_text_and_settings()
{
  UIManager a, b;
  build_hud(a);
  build_main_menu(a, "Meu \"Jogo\"");
  a.show("HUD");
  const std::string t = a.screen_to_text("MainMenu");
  std::string err;
  CHECK(b.load_screen_text(t, &err));
  CHECK(b.screen("MainMenu") && b.screen("MainMenu")->root->find("Title")->text == "Meu \"Jogo\"");
  CHECK(b.screen_to_text("MainMenu") == t); /* ida e volta idêntica */

  a.vars.set("Health", 10);
  a.vars.set("Ammo", 7);
  a.vars.set("MagSize", 30);
  a.vars.set_text("Interact.Prompt", "[E] Abrir");
  b.vars.set("Health", 10);
  b.vars.set("Ammo", 7);
  b.vars.set("MagSize", 30);
  b.vars.set_text("Interact.Prompt", "[E] Abrir");
  const std::string hud_layout = a.screen_to_text("HUD");
  CHECK(b.load_screen_text(hud_layout, &err));
  CHECK(b.screen("HUD")->root->find("AmmoText")->text == "7 / 30");
  CHECK(b.screen("HUD")->root->find("InteractPrompt")->visible);
  b.vars.set("Health", 80);
  b.update(0.2f);
  CHECK(near(b.screen("HUD")->root->find("HealthBar")->fill, 0.8f));
  CHECK(b.screen("HUD")->root->find("HealthBar")->color.g > 0.15f);

  const std::string bad = "screen X\nw Button B2 - amin=zzz\n";
  CHECK(!b.load_screen_text(bad, &err) && err.find("linha 2") == 0 && !b.screen("X"));
  CHECK(!b.load_screen_text("screen Y\nw Botao N - \n", &err));

  SettingsStore st;
  st.data.quality = 3; st.data.res_w = 1920; st.data.res_h = 1080; st.data.volume[2] = 0.25f; st.data.ui_scale = 1.25f;
  SettingsStore st2;
  CHECK(st2.deserialize(st.serialize()) && st2.data.quality == 3 && near(st2.data.volume[2], 0.25f) && st2.data.res_h == 1080);
  CHECK(!st2.deserialize("ui_scale=9\n") && near(st2.data.ui_scale, 1.25f)); /* inválido: nada muda */
  CHECK(!st2.deserialize("vol_master=2\n"));
  const std::string path = "/tmp/fn_settings_test.cfg";
  CHECK(st.save(path));
  SettingsStore st3;
  CHECK(st3.load(path) && st3.data.quality == 3);
  int gfx = 0;
  st3.on_graphics_changed = [&](const SettingsData &) { gfx++; };
  rt::AudioSystem au;
  st3.apply(&au, nullptr);
  st3.apply(&au, nullptr); /* sem mudança gráfica: não notifica de novo */
  st3.data.quality = 0;
  st3.apply(&au, nullptr);
  CHECK(gfx == 2 && near(au.group_volume("sfx"), 0.25f));
}

static void test_hud_config_file()
{
  std::ifstream file("fanatic_hud.layout", std::ios::binary);
  std::ostringstream contents;
  contents << file.rdbuf();
  UIManager ui;
  ui.vars.set("Health", 80);
  ui.vars.set("Stamina", 50);
  ui.vars.set("Ammo", 7);
  ui.vars.set("MagSize", 30);
  std::string error;
  CHECK(file.good() && ui.load_screen_text(contents.str(), &error));
  CHECK(near(ui.screen("HUD")->root->find("HealthBar")->fill, 0.8f));
  CHECK(ui.screen("HUD")->root->find("StaminaBar")->visible);
  CHECK(!ui.screen("HUD")->root->find("HealthBar")->visible);
  CHECK(ui.screen("HUD")->root->find("AmmoText")->text == "7 / 30");
}

static void test_pause_config_file()
{
  std::ifstream file("fanatic_pause.layout", std::ios::binary);
  std::ostringstream contents;
  contents << file.rdbuf();
  UIManager ui;
  build_pause_menu(ui);
  Widget *pause = ui.screen("Pause")->root.get();
  for (const char *name : {"Save", "Load"}) {
    Widget *button = pause->add(WidgetType::Button, name);
    button->click_event = name == std::string("Save") ? "goto:SaveSlots" : "goto:LoadSlots";
  }
  std::string error;
  CHECK(file.good() && ui.load_screen_text(contents.str(), &error));
  pause = ui.screen("Pause")->root.get();
  const char *names[] = {"Resume", "EditHUD", "Save", "Load", "Settings", "Exit"};
  const float y[] = {-160, -94, -28, 38, 104, 170};
  for (int i = 0; i < 6; i++) {
    Widget *button = pause->find(names[i]);
    CHECK(button && button->visible);
    CHECK(button && near((button->offset_min.y + button->offset_max.y) * 0.5f, y[i]));
  }
  CHECK(pause->find("EditHUD")->click_event == "goto:HUDEditor");
}

static void test_glue()
{
  rt::Runtime r;
  rt::CameraView v;
  r.cameras.add_camera("Jogo", v);
  r.cameras.set_game_camera("Jogo");
  CHECK(r.start());
  rt::SceneDesc menu, game;
  menu.name = "MainMenu";
  menu.small_area = true;
  game.name = "Gameplay";
  game.make_tasks = [] { return std::vector<rt::LoadTask>{{"a", 1.0f, [] { std::this_thread::sleep_for(std::chrono::milliseconds(15)); return true; }}}; };
  r.scenes.register_scene(menu);
  r.scenes.register_scene(game);
  r.scenes.loading_config.min_display = 0.1f;
  r.scenes.load_initial("MainMenu");

  UIManager ui;
  ui.set_screen_size(1280, 720);
  build_hud(ui);
  build_main_menu(ui, "TESTE");
  build_pause_menu(ui);
  build_loading_screen(ui, r.scenes.loading_config);
  SettingsStore st;
  build_settings_menu(ui, st, &r.audio);
  const std::vector<std::string> acts = {"Jump", "Interact"};
  r.input.define_action("Jump");
  r.input.define_action("Interact");
  r.input.bind("Jump", {rt::Device::Key, ' '});
  build_controls_menu(ui, r.input, acts);
  UIRuntimeGlue glue(ui, r);
  glue.set_rebindable_actions(acts);
  bool exited = false;
  glue.on_exit = [&] { exited = true; };
  std::vector<rt::Actor> none;
  auto frame = [&](float dt) { r.tick(dt, none, rt::Listener()); glue.update(dt); };

  frame(0.016f);
  CHECK(ui.is_visible("MainMenu") && !ui.is_visible("HUD")); /* MainMenu é cena normal com menu */
  ui.accept(); /* Play → scene:Gameplay com loading */
  bool saw_loading = false;
  for (int i = 0; i < 400 && (r.scenes.busy() || r.scenes.current_scene() != "Gameplay"); i++) {
    frame(0.05f);
    saw_loading |= ui.is_visible("Loading");
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  for (int i = 0; i < 20; i++) frame(0.05f);
  CHECK(saw_loading && r.scenes.current_scene() == "Gameplay");
  CHECK(ui.is_visible("HUD") && !ui.is_visible("MainMenu") && !ui.is_visible("Loading"));

  /* Pausa pela ação do runtime → tela Pause; Esc (UICancel) retoma. */
  r.input.define_action("Pause");
  r.input.bind(rt::Runtime::kActionPause, {rt::Device::Key, 'P'});
  r.input.set_key('P', true);
  frame(0.016f);
  r.input.set_key('P', false);
  frame(0.016f);
  CHECK(r.state() == rt::RuntimeState::Paused && ui.is_visible("Pause"));
  r.input.set_key(27, true);
  frame(0.016f);
  r.input.set_key(27, false);
  frame(0.016f);
  CHECK(r.state() == rt::RuntimeState::Running && !ui.is_visible("Pause"));

  /* Cutscene esconde o HUD e devolve. */
  rt::CutsceneDesc cs;
  cs.name = "c";
  cs.duration = 0.5f;
  r.cutscenes.define(cs);
  r.cutscenes.start("c");
  frame(0.016f);
  CHECK(!ui.is_visible("HUD"));
  frame(1.0f);
  frame(0.016f);
  CHECK(ui.is_visible("HUD"));

  /* Reconfiguração de controle pela UI. */
  ui.goto_screen("Controls");
  frame(0.016f);
  Widget *rb = W(ui, "Controls", "Rebind_Jump");
  CHECK(rb->text == "Jump: Espaço");
  ui.pointer_down(rb->rect.center());
  ui.pointer_up(rb->rect.center());
  CHECK(r.input.rebinding());
  r.input.set_key('J', true);
  r.input.set_key('J', false);
  frame(0.016f);
  CHECK(rb->text == "Jump: J");

  /* Sair. */
  ui.close_menus();
  ui.goto_screen("MainMenu");
  frame(0.016f);
  const Vec2 c = W(ui, "MainMenu", "Exit")->rect.center();
  ui.pointer_down(c);
  ui.pointer_up(c);
  CHECK(exited);
}

int main()
{
  test_bindings_layout();
  test_menu_input();
  test_text_and_settings();
  test_hud_config_file();
  test_pause_config_file();
  test_glue();
  std::printf("%d verificações, %d falhas\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
