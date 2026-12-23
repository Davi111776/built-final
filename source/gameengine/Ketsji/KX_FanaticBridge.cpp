/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "KX_FanaticBridge.h"

#include <cstdio>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>

#include "BLF_api.h"
#include "DRW_render.h"
#include "FRT_Runtime.h"
#include "FUI_Presets.h"
#include "GPU_immediate.h"
#include "GPU_matrix.h"
#include "GPU_state.h"
#include "KX_Camera.h"
#include "KX_FanaticAudio.h"
#include "KX_FanaticScene.h"
#include "KX_Scene.h"
#include "RAS_ICanvas.h"
#include "SCA_IInputDevice.h"
#ifdef WITH_SDL
#  include "DEV_Joystick.h"
#endif

namespace frt = fanatic::runtime;
namespace fui = fanatic::ui;

static std::unique_ptr<frt::Runtime> g_runtime;
static std::unique_ptr<fui::UIManager> g_ui;
static std::unique_ptr<fui::UIRuntimeGlue> g_glue;
static std::unique_ptr<KX_FanaticSceneLink> g_link;
static bool g_exit = false;
static bool g_mouse_was_down = false;
static bool g_was_paused = false;
static RAS_ICanvas::RAS_MouseState g_old_mouse = RAS_ICanvas::MOUSE_INVISIBLE;
static bool g_warned = false;
static float g_elapsed = 0.0f;
static float g_next_report = 5.0f;
static constexpr const char *kHudLayoutPath = "fanatic_hud.layout";
static bool g_hud_editor_active = false;
static bool g_hud_dragging = false;
static fui::Widget *g_hud_selected = nullptr;
static fui::Vec2 g_hud_last_mouse;
static std::unordered_map<fui::Widget *, bool> g_hud_editor_visibility;

static void visit_widgets(fui::Widget *root, const std::function<void(fui::Widget *)> &fn)
{
  if (!root) return;
  fn(root);
  for (auto &child : root->children) visit_widgets(child.get(), fn);
}

static void update_editor_selection_label()
{
  if (fui::Screen *editor = g_ui ? g_ui->screen("HUDEditor") : nullptr) {
    if (fui::Widget *label = editor->root->find("Selection")) {
      if (!g_hud_selected) {
        label->text = "Selecionado: nenhum";
      }
      else {
        const auto it = g_hud_editor_visibility.find(g_hud_selected);
        const bool visible = it == g_hud_editor_visibility.end() || it->second;
        label->text = "Selecionado: " + g_hud_selected->name + (visible ? " (visível)" : " (oculto)");
      }
    }
  }
}

static void begin_hud_editor()
{
  if (g_hud_editor_active || !g_ui) return;
  fui::Screen *hud = g_ui->screen("HUD");
  if (!hud) return;
  g_hud_editor_visibility.clear();
  visit_widgets(hud->root.get(), [](fui::Widget *widget) {
    if (widget->parent) {
      g_hud_editor_visibility[widget] = widget->visible;
      widget->visible = true;
    }
  });
  g_hud_selected = nullptr;
  g_hud_dragging = false;
  g_hud_editor_active = true;
  update_editor_selection_label();
}

static void finish_hud_editor()
{
  if (!g_hud_editor_active) return;
  for (const auto &entry : g_hud_editor_visibility) {
    entry.first->visible = entry.second;
  }
  g_hud_editor_visibility.clear();
  g_hud_selected = nullptr;
  g_hud_dragging = false;
  g_hud_editor_active = false;
}

static bool save_hud_layout()
{
  fui::Screen *hud = g_ui ? g_ui->screen("HUD") : nullptr;
  if (!hud) return false;
  visit_widgets(hud->root.get(), [](fui::Widget *widget) {
    if (!widget->parent) return;
    const auto it = g_hud_editor_visibility.find(widget);
    if (it != g_hud_editor_visibility.end()) widget->visible = it->second;
  });
  const std::string layout = g_ui->screen_to_text("HUD");
  std::ofstream output(kHudLayoutPath, std::ios::binary | std::ios::trunc);
  if (!output || !(output << layout)) {
    visit_widgets(hud->root.get(), [](fui::Widget *widget) {
      if (widget->parent) widget->visible = true;
    });
    g_ui->notify(std::string("Não foi possível salvar ") + kHudLayoutPath);
    std::printf("[Fanatic] erro ao salvar layout do HUD: %s\n", kHudLayoutPath);
    return false;
  }
  output.close();
  const bool saved = !output.fail();
  visit_widgets(hud->root.get(), [](fui::Widget *widget) {
    if (widget->parent) widget->visible = true;
  });
  if (saved) {
    g_ui->notify(std::string("HUD salvo em ") + kHudLayoutPath);
    return true;
  }
  g_ui->notify(std::string("Erro ao finalizar ") + kHudLayoutPath);
  return false;
}

static fui::Widget *hud_widget_at(fui::Widget *root, fui::Vec2 point)
{
  if (!root || !root->visible) return nullptr;
  for (size_t i = root->children.size(); i-- > 0;) {
    if (fui::Widget *hit = hud_widget_at(root->children[i].get(), point)) return hit;
  }
  return root->parent && root->rect.contains(point) ? root : nullptr;
}

static bool editor_control_at(fui::Vec2 point)
{
  fui::Screen *editor = g_ui ? g_ui->screen("HUDEditor") : nullptr;
  if (!editor) return false;
  bool hit = false;
  visit_widgets(editor->root.get(), [&](fui::Widget *widget) {
    hit |= widget->focusable() && widget->rect.contains(point);
  });
  return hit;
}

static void add_hud_widget(fui::WidgetType type)
{
  fui::Screen *hud = g_ui ? g_ui->screen("HUD") : nullptr;
  if (!hud) return;
  static int next_id = 1;
  const char *type_name[] = {"Panel", "Text", "Image", "Button", "ProgressBar", "Crosshair", "Toggle", "Slider"};
  std::string name;
  do {
    name = "Custom" + std::string(type_name[(int)type]) + std::to_string(next_id++);
  } while (hud->root->find(name));
  fui::Widget *widget = hud->root->add(type, name);
  widget->set_fixed({0.5f, 0.5f}, {0.5f, 0.5f}, {0, 0}, {type == fui::WidgetType::Crosshair ? 32.0f : 220.0f, 44.0f});
  if (type == fui::WidgetType::Text || type == fui::WidgetType::Button ||
      type == fui::WidgetType::Toggle) {
    widget->text = name;
  }
  if (type == fui::WidgetType::ProgressBar) widget->fill = 0.65f;
  g_hud_editor_visibility[widget] = true;
  g_hud_selected = widget;
  update_editor_selection_label();
}

static void delete_selected_hud_widget()
{
  if (!g_hud_selected || !g_hud_selected->parent) return;
  const std::string name = g_hud_selected->name;
  visit_widgets(g_hud_selected, [](fui::Widget *widget) { g_hud_editor_visibility.erase(widget); });
  if (g_ui->remove_widget("HUD", name)) g_hud_selected = nullptr;
  update_editor_selection_label();
}

static void create_ui()
{
  g_ui = std::make_unique<fui::UIManager>();
  fui::build_hud(*g_ui);
  fui::build_pause_menu(*g_ui);
  fui::build_hud_editor(*g_ui);
  if (fui::Screen *menu = g_ui->screen("Pause")) {
    /* Ainda sem destino: ficam escondidos. */
    for (const char *name : {"Settings", "MainMenu"}) {
      if (fui::Widget *button = menu->root->find(name)) {
        button->visible = false;
      }
    }
  }
  if (fui::Screen *hud = g_ui->screen("HUD")) {
    if (fui::Widget *cross = hud->root->find("Crosshair")) {
      cross->set_fixed({0.5f, 0.5f}, {0.5f, 0.5f}, {0, 0}, {32, 32});
    }
  }
  g_ui->vars.set("Health", 100.0);
  g_ui->vars.set("Stamina", 100.0);
  g_ui->vars.set("Ammo", 0.0);
  g_ui->vars.set("MagSize", 0.0);
  g_ui->vars.set("Coins", 0.0);
  g_ui->vars.set("Score", 0.0);
  std::ifstream layout_file(kHudLayoutPath, std::ios::binary);
  if (layout_file) {
    std::ostringstream contents;
    contents << layout_file.rdbuf();
    std::string error;
    if (!g_ui->load_screen_text(contents.str(), &error)) {
      std::printf("[Fanatic] layout do HUD inválido (%s): %s\n", kHudLayoutPath, error.c_str());
    }
  }
  fui::build_loading_screen(*g_ui, g_runtime->scenes.loading_config);
  fui::Screen *editor = g_ui->screen("HUDEditor");
  if (editor) {
    const fui::WidgetType types[] = {fui::WidgetType::Panel,
                                     fui::WidgetType::Text,
                                     fui::WidgetType::Image,
                                     fui::WidgetType::Button,
                                     fui::WidgetType::ProgressBar,
                                     fui::WidgetType::Crosshair,
                                     fui::WidgetType::Toggle,
                                     fui::WidgetType::Slider};
    const char *names[] = {"Panel", "Text", "Image", "Button", "ProgressBar", "Crosshair", "Toggle", "Slider"};
    for (size_t i = 0; i < 8; i++) {
      if (fui::Widget *button = editor->root->find(std::string("Add_") + names[i])) {
        button->on_click = [type = types[i]](fui::Widget &) { add_hud_widget(type); };
      }
    }
    if (fui::Widget *button = editor->root->find("ToggleSelected")) {
      button->on_click = [](fui::Widget &) {
        if (!g_hud_selected) return;
        bool &visible = g_hud_editor_visibility[g_hud_selected];
        visible = !visible;
        update_editor_selection_label();
      };
    }
    if (fui::Widget *button = editor->root->find("DeleteSelected")) {
      button->on_click = [](fui::Widget &) { delete_selected_hud_widget(); };
    }
    if (fui::Widget *button = editor->root->find("SaveLayout")) {
      button->on_click = [](fui::Widget &) { save_hud_layout(); };
    }
  }
  g_ui->show("HUD");
}

static bool held(SCA_IInputDevice *device, SCA_IInputDevice::SCA_EnumInputs code)
{
  SCA_InputEvent &event = device->GetInput(code);
  return event.Find(SCA_InputEvent::ACTIVE) || event.Find(SCA_InputEvent::JUSTACTIVATED);
}

/* Ações do jogo e do menu. Esc continua sendo a tecla de saída do UPBGE. */
static void bind_game_keys()
{
  frt::InputManager &in = g_runtime->input;
  in.bind(frt::Runtime::kActionPause, {frt::Device::Key, 'P', 1.0f});
  in.bind(frt::Runtime::kActionPause, {frt::Device::GamepadButton, 6, 1.0f}); /* Start */
}

/* Repassa teclado, mouse e controle do UPBGE para o Fanatic. */
static void feed_input(SCA_IInputDevice *device, RAS_ICanvas *canvas)
{
  frt::InputManager &in = g_runtime->input;
  static const struct {
    SCA_IInputDevice::SCA_EnumInputs engine;
    int code;
  } keys[] = {
      {SCA_IInputDevice::PKEY, 'P'},
      {SCA_IInputDevice::WKEY, 'W'},
      {SCA_IInputDevice::AKEY, 'A'},
      {SCA_IInputDevice::SKEY, 'S'},
      {SCA_IInputDevice::DKEY, 'D'},
      {SCA_IInputDevice::UPARROWKEY, 1001},
      {SCA_IInputDevice::DOWNARROWKEY, 1002},
      {SCA_IInputDevice::LEFTARROWKEY, 1003},
      {SCA_IInputDevice::RIGHTARROWKEY, 1004},
      {SCA_IInputDevice::RETKEY, 13},
      {SCA_IInputDevice::SPACEKEY, 32},
      {SCA_IInputDevice::BACKSPACEKEY, 27},
  };
  for (const auto &key : keys) {
    in.set_key(key.code, held(device, key.engine));
  }

#ifdef WITH_SDL
  DEV_Joystick *joy = DEV_Joystick::GetInstance(0);
  if (joy && joy->Connected()) {
    for (int button : {0, 1, 6, 11, 12, 13, 14}) {
      in.set_gamepad_button(button, joy->aButtonPressIsPositive(button));
    }
  }
#endif

  if (g_runtime->state() == frt::RuntimeState::Paused) {
    const fui::Vec2 mouse = {
        float(device->GetInput(SCA_IInputDevice::MOUSEX).m_values.back()),
        float(device->GetInput(SCA_IInputDevice::MOUSEY).m_values.back())};
    const bool down = held(device, SCA_IInputDevice::LEFTMOUSE);
    g_ui->set_screen_size(float(canvas->GetWidth()), float(canvas->GetHeight()));
    const bool editing_hud = g_ui->is_visible("HUDEditor");
    if (editing_hud && !g_hud_editor_active) begin_hud_editor();
    else if (!editing_hud && g_hud_editor_active) finish_hud_editor();

    if (editing_hud) {
      if (down && !g_mouse_was_down) {
        g_ui->pointer_move(mouse);
        if (editor_control_at(mouse)) {
          g_ui->pointer_down(mouse);
        }
        else {
          g_hud_selected = hud_widget_at(g_ui->screen("HUD")->root.get(), mouse);
          g_hud_dragging = g_hud_selected != nullptr;
          g_hud_last_mouse = mouse;
          update_editor_selection_label();
        }
      }
      else if (down && g_mouse_was_down && g_hud_dragging && g_hud_selected) {
        const float scale = g_ui->ui_scale();
        const float dx = (mouse.x - g_hud_last_mouse.x) / scale;
        const float dy = (mouse.y - g_hud_last_mouse.y) / scale;
        g_hud_selected->offset_min.x += dx;
        g_hud_selected->offset_max.x += dx;
        g_hud_selected->offset_min.y += dy;
        g_hud_selected->offset_max.y += dy;
        g_hud_last_mouse = mouse;
      }
      else if (down) {
        g_ui->pointer_move(mouse);
      }
      else if (g_mouse_was_down) {
        if (g_hud_dragging) {
          g_hud_dragging = false;
        }
        else {
          g_ui->pointer_up(mouse);
        }
      }
      else {
        g_ui->pointer_move(mouse);
      }
    }
    else {
      g_ui->pointer_move(mouse);
      if (down && !g_mouse_was_down) {
        g_ui->pointer_down(mouse);
      }
      else if (!down && g_mouse_was_down) {
        g_ui->pointer_up(mouse);
      }
    }
    g_mouse_was_down = down;
  }
  else {
    finish_hud_editor();
    g_mouse_was_down = false;
  }
}

/* Lê as propriedades de jogo da câmera ativa para alimentar o HUD. */
static void update_ui(KX_Camera *cam, RAS_ICanvas *canvas, float dt)
{
  for (const char *name : {"Health", "Stamina", "Ammo", "MagSize", "Coins", "Score"}) {
    if (EXP_Value *prop = cam->GetProperty(name)) {
      g_ui->vars.set(name, prop->GetNumber());
    }
  }
  g_glue->update(dt); /* menus, pausa, navegação e animações */

  /* Mostra o cursor só enquanto o menu está aberto. */
  const bool paused = g_runtime->state() == frt::RuntimeState::Paused;
  if (paused != g_was_paused) {
    if (paused) {
      g_old_mouse = canvas->GetMouseState();
      canvas->SetMouseState(RAS_ICanvas::MOUSE_NORMAL);
    }
    else {
      canvas->SetMouseState(g_old_mouse);
    }
    g_was_paused = paused;
  }
}

static void fill_rect(unsigned int pos, const fui::Rect &r, const fui::Color &c, int height)
{
  immUniformColor4f(c.r, c.g, c.b, c.a);
  immRectf(pos, r.x, height - (r.y + r.h), r.x + r.w, height - r.y);
}

void KX_FanaticDraw(int width, int height)
{
  if (!g_ui) {
    return;
  }
  g_ui->set_screen_size(float(width), float(height));
  auto commands = g_ui->build_draw_list();
  if (g_hud_editor_active && g_hud_selected) {
    fui::DrawCmd selection;
    selection.kind = fui::DrawCmd::Outline;
    selection.rect = {g_hud_selected->rect.x - 3,
                      g_hud_selected->rect.y - 3,
                      g_hud_selected->rect.w + 6,
                      g_hud_selected->rect.h + 6};
    selection.color = {1.0f, 0.85f, 0.1f, 1.0f};
    commands.push_back(selection);
  }

  DRW_state_reset();
  GPU_matrix_reset();
  GPU_matrix_ortho_set(0, width, 0, height, -100, 100);
  GPU_depth_test(GPU_DEPTH_ALWAYS);
  GPU_face_culling(GPU_CULL_NONE);

  /* Na ordem da lista, para que os textos fiquem sobre os fundos. */
  for (const fui::DrawCmd &cmd : commands) {
    GPU_blend(GPU_BLEND_ALPHA);
    if (cmd.kind == fui::DrawCmd::Text) {
      if (cmd.text.empty()) {
        continue;
      }
      BLF_size(blf_mono_font, cmd.font_size);
      const float w = BLF_width(blf_mono_font, cmd.text.c_str(), cmd.text.size());
      float x = cmd.rect.x;
      if (cmd.align == fui::TextAlign::Center) {
        x += (cmd.rect.w - w) * 0.5f;
      }
      else if (cmd.align == fui::TextAlign::Right) {
        x += cmd.rect.w - w;
      }
      const float y = height - (cmd.rect.y + cmd.rect.h * 0.5f + cmd.font_size * 0.35f);
      BLF_color4f(blf_mono_font, cmd.color.r, cmd.color.g, cmd.color.b, cmd.color.a);
      BLF_position(blf_mono_font, x, y, 0.0f);
      BLF_draw(blf_mono_font, cmd.text.c_str(), cmd.text.size());
    }
    else if (cmd.kind != fui::DrawCmd::Image) { /* imagens: ainda não */
      GPUVertFormat *format = immVertexFormat();
      const unsigned int pos = GPU_vertformat_attr_add(
          format, "pos", GPU_COMP_F32, 2, GPU_FETCH_FLOAT);
      immBindBuiltinProgram(GPU_SHADER_3D_UNIFORM_COLOR);
      const fui::Rect &r = cmd.rect;
      if (cmd.kind == fui::DrawCmd::FillRect) {
        fill_rect(pos, r, cmd.color, height);
      }
      else { /* contorno */
        fill_rect(pos, {r.x, r.y, r.w, 2}, cmd.color, height);
        fill_rect(pos, {r.x, r.y + r.h - 2, r.w, 2}, cmd.color, height);
        fill_rect(pos, {r.x, r.y, 2, r.h}, cmd.color, height);
        fill_rect(pos, {r.x + r.w - 2, r.y, 2, r.h}, cmd.color, height);
      }
      immUnbindProgram();
    }
  }
  GPU_blend(GPU_BLEND_NONE);
}

void KX_FanaticTick(KX_Scene *scene, float dt, SCA_IInputDevice *device, RAS_ICanvas *canvas)
{
  KX_Camera *cam = scene ? scene->GetActiveCamera() : nullptr;
  if (!cam) {
    return;
  }

  const MT_Vector3 pos = cam->NodeGetWorldPosition();
  const MT_Vector3 fwd = cam->NodeGetWorldOrientation() * MT_Vector3(0.0f, 0.0f, -1.0f);
  frt::CameraView view;
  view.position = {float(pos.x()), float(pos.y()), float(pos.z())};
  view.forward = {float(fwd.x()), float(fwd.y()), float(fwd.z())};

  if (!g_runtime) {
    g_runtime = std::make_unique<frt::Runtime>();
    g_runtime->cameras.add_camera("Main", view);
    g_runtime->cameras.set_game_camera("Main");
  }
  g_runtime->cameras.update_camera("Main", view);

  if (g_runtime->state() == frt::RuntimeState::Stopped) {
    std::string warning;
    if (!g_runtime->start(&warning)) {
      if (!g_warned) {
        std::printf("[Fanatic] runtime nao iniciou: %s\n", warning.c_str());
        g_warned = true;
      }
      return;
    }
    std::printf("[Fanatic] runtime iniciado\n");
  }

  frt::Listener listener;
  listener.position = view.position;
  listener.forward = view.forward;
  const MT_Vector3 up = cam->NodeGetWorldOrientation() * MT_Vector3(0.0f, 1.0f, 0.0f);
  listener.up = {float(up.x()), float(up.y()), float(up.z())};
  if (!g_ui) {
    create_ui();
    g_glue = std::make_unique<fui::UIRuntimeGlue>(*g_ui, *g_runtime);
    g_glue->on_exit = []() { g_exit = true; };
    bind_game_keys();
    if (auto audio = KX_FanaticCreateAudio()) {
      g_runtime->audio.set_backend(audio);
    }
    /* Depois da UI e da glue: a ligação encadeia os callbacks delas. */
    g_link = std::make_unique<KX_FanaticSceneLink>(*g_runtime, *g_ui);
  }

  g_link->begin_frame(scene);
  feed_input(device, canvas);
  g_runtime->tick(dt, g_link->actors(), listener);
  g_link->end_frame(dt);
  update_ui(cam, canvas, dt);

  g_elapsed += dt;
  if (g_elapsed >= g_next_report) {
    std::printf("[Fanatic] runtime ativo ha %.0f s\n", g_elapsed);
    g_next_report += 5.0f;
  }
  std::fflush(stdout);
}

bool KX_FanaticPaused()
{
  return g_runtime && g_runtime->state() == frt::RuntimeState::Paused;
}

bool KX_FanaticWantsExit()
{
  return g_exit;
}

void KX_FanaticStop()
{
  g_link.reset();
  g_glue.reset();
  g_exit = false;
  g_mouse_was_down = false;
  g_was_paused = false;
  finish_hud_editor();
  g_hud_selected = nullptr;
  g_hud_editor_visibility.clear();
  if (g_runtime) {
    g_runtime->stop();
    g_runtime.reset();
    std::printf("[Fanatic] runtime encerrado\n");
    std::fflush(stdout);
  }
  g_ui.reset();
  g_warned = false;
  g_elapsed = 0.0f;
  g_next_report = 5.0f;
}
