/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

/** \file
 * Fanatic UI (Módulo 5): widgets, ancoragem/escala, bindings por evento, animações
 * simples, navegação (mouse/teclado/gamepad/touch) e lista de desenho.
 *
 * O módulo NÃO desenha: `build_draw_list()` devolve comandos (retângulo, texto,
 * imagem, contorno) que um renderer (Fanatic Renderer / Blender) precisa consumir.
 */

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "FRT_Input.h"
#include "FRT_Math.h"

namespace fanatic::ui {

using runtime::Ease;

struct Vec2 {
  float x = 0, y = 0;
};
struct Rect {
  float x = 0, y = 0, w = 0, h = 0;
  bool contains(Vec2 p) const { return p.x >= x && p.x <= x + w && p.y >= y && p.y <= y + h; }
  Vec2 center() const { return {x + w * 0.5f, y + h * 0.5f}; }
};
struct Color {
  float r = 1, g = 1, b = 1, a = 1;
};

/** Valor de variável de jogo: número (bool = 0/1) ou texto. */
struct Value {
  bool is_text = false;
  double n = 0;
  std::string s;
  static Value num(double v) { Value x; x.n = v; return x; }
  static Value text(std::string v) { Value x; x.is_text = true; x.s = std::move(v); return x; }
  bool operator==(const Value &o) const { return is_text == o.is_text && n == o.n && s == o.s; }
  std::string str() const;
  bool truthy() const { return is_text ? !s.empty() : n != 0.0; }
};

/** Variáveis do jogo. Widgets assinam e só são atualizados quando o valor MUDA. */
class VarStore {
 public:
  void set(const std::string &name, const Value &v);
  void set(const std::string &name, double v) { set(name, Value::num(v)); }
  void set_text(const std::string &name, const std::string &v) { set(name, Value::text(v)); }
  bool has(const std::string &n) const { return vars_.count(n) != 0; }
  Value get(const std::string &n) const;
  double number(const std::string &n, double def = 0) const;
  int subscribe(const std::string &name, std::function<void(const Value &)> cb);
  void unsubscribe(int token);
  size_t subscriber_count() const { return subs_.size(); }

 private:
  struct Sub {
    int token;
    std::string name;
    std::function<void(const Value &)> cb;
  };
  std::map<std::string, Value> vars_;
  std::vector<Sub> subs_;
  int next_ = 1;
};

enum class WidgetType : unsigned char { Panel, Text, Image, Button, ProgressBar, Crosshair, Toggle, Slider };
enum class VisualState : unsigned char { Normal, Hover, Pressed, Focused, Disabled };
enum class TextAlign : unsigned char { Left, Center, Right };
enum class Dir : unsigned char { Up, Down, Left, Right };

struct Screen;

class Widget {
 public:
  Widget(WidgetType t, std::string n, Screen *s) : type(t), name(std::move(n)), screen(s) {}
  Widget *add(WidgetType t, const std::string &n);
  Widget *find(const std::string &n);
  /** Âncora em ponto (0..1), pivô (0..1), posição e tamanho em px de referência. */
  void set_fixed(Vec2 anchor, Vec2 pivot, Vec2 pos, Vec2 size);
  /** Preenche o pai com margens (px de referência). */
  void set_stretch(float l, float t, float r, float b);
  bool focusable() const;
  bool effectively_visible() const;

  WidgetType type;
  std::string name;
  Screen *screen;
  Widget *parent = nullptr;
  std::vector<std::unique_ptr<Widget>> children;

  Vec2 anchor_min{0, 0}, anchor_max{1, 1}, offset_min{0, 0}, offset_max{0, 0};
  bool visible = true, enabled = true;
  float alpha = 1.0f, scale = 1.0f;
  Color color{1, 1, 1, 1}; /* texto / preenchimento / tinta */
  Color bg{0, 0, 0, 0};
  std::string text, image;
  float font_size = 24.0f;
  TextAlign align = TextAlign::Center;
  float fill = 1.0f;                      /* ProgressBar */
  float value = 0, min_value = 0, max_value = 1; /* Slider */
  bool checked = false;                   /* Toggle */
  float hover_scale = 1.05f;

  std::string nav[4];                     /* destino explícito por direção (nome) */
  std::string click_event, change_event;
  std::string bind_var;                   /* Slider/Toggle: variável de duas vias */
  std::vector<int> binding_tokens;
  std::string fill_binding_var, visible_binding_var, color_below_binding_var;
  float fill_binding_min = 0.0f, fill_binding_max = 1.0f;
  bool visible_binding_invert = false, has_color_below_binding = false;
  double color_below_threshold = 0.0;
  Color color_below_color, color_below_normal;
  std::vector<std::string> text_binding_vars;
  std::string text_binding_format;
  std::function<void(Widget &)> on_click, on_change;

  VisualState state = VisualState::Normal;
  Rect rect; /* resolvido por layout */
};

struct Screen {
  std::string name;
  std::unique_ptr<Widget> root;
  int layer = 0;
  bool visible = false;
  bool modal = false;        /* bloqueia a interação das telas de baixo */
  bool interactive = true;
  bool use_safe_area = true;
  std::string last_focus;
  int order = 0;
  std::vector<int> var_tokens;
};

struct DrawCmd {
  enum Kind : unsigned char { FillRect, Text, Image, Outline } kind = FillRect;
  Rect rect;
  Color color;
  std::string text; /* texto ou caminho da imagem */
  float font_size = 0;
  TextAlign align = TextAlign::Center;
};

enum class AnimProp : unsigned char { Alpha, Scale, OffsetX, OffsetY, Fill };

class UIManager {
 public:
  VarStore vars;
  /** Saída de eventos (ex.: "ui:click:MainMenu.Play", "scene:Vila", "game:exit"). */
  std::function<void(const std::string &)> emit;

  /* --- Telas --- */
  Screen *create_screen(const std::string &name, int layer = 0, bool modal = false, bool interactive = true);
  Screen *screen(const std::string &name);
  bool remove_screen(const std::string &name);
  bool remove_widget(const std::string &screen, const std::string &widget);
  bool show(const std::string &name);
  bool hide(const std::string &name);
  bool is_visible(const std::string &name) const;
  /** Pilha de menus: esconde o menu atual e mostra `name`. */
  bool goto_screen(const std::string &name);
  bool back();
  size_t menu_depth() const { return stack_.size(); }
  void close_menus(); /* esconde toda a pilha de menus */

  /* --- Resolução / escala / acessibilidade --- */
  void set_screen_size(float w, float h) { sw_ = w; sh_ = h; }
  void set_reference(float rw, float rh, float match = 0.5f) { rw_ = rw; rh_ = rh; match_ = match; }
  void set_safe_area(Rect r) { safe_ = r; has_safe_ = true; }
  void set_user_scale(float s) { user_scale_ = runtime::clampf(s, 0.5f, 2.0f); }
  void set_reduce_motion(bool b) { reduce_motion_ = b; }
  void set_high_contrast(bool b) { high_contrast_ = b; }
  float ui_scale() const;

  /* --- Bindings (por evento; atualizam só quando a variável muda) --- */
  bool bind_fill(const std::string &scr, const std::string &w, const std::string &var, float vmin, float vmax);
  bool bind_text(const std::string &scr, const std::string &w, const std::vector<std::string> &vars,
                 const std::string &fmt = "{0}");
  bool bind_visible(const std::string &scr, const std::string &w, const std::string &var, bool invert = false);
  bool bind_color_below(const std::string &scr, const std::string &w, const std::string &var, double threshold,
                        Color below);
  /** Duas vias (Slider/Toggle): widget ↔ variável. */
  bool bind_value(const std::string &scr, const std::string &w, const std::string &var);

  /* --- Animação e notificações --- */
  void animate(Widget &w, AnimProp p, float to, float duration, Ease e = Ease::SmoothStep);
  void notify(const std::string &text, float seconds = 3.0f);

  /* --- Entrada --- */
  void pointer_move(Vec2 p);
  void pointer_down(Vec2 p);
  void pointer_up(Vec2 p);
  void navigate(Dir d);
  void accept();
  void cancel();
  /** Lê ações UIUp/UIDown/UILeft/UIRight/UIAccept/UICancel (use `define_ui_actions`). */
  void process_input(const runtime::InputManager &in);
  static void define_ui_actions(runtime::InputManager &in);
  Widget *focused() const { return focused_; }
  void focus(Widget *w);

  void update(float dt);
  std::vector<DrawCmd> build_draw_list();

  /* --- Layout em texto --- */
  std::string screen_to_text(const std::string &name) const;
  bool load_screen_text(const std::string &text, std::string *error = nullptr);

 private:
  struct Anim {
    Widget *w;
    AnimProp p;
    float from, to, t, dur;
    Ease e;
  };
  std::vector<Screen *> active_screens(bool only_interactive) const; /* topo primeiro */
  void layout_all();
  Widget *hit_test(Vec2 p) const;
  std::vector<Widget *> focusables(Screen &s) const;
  Screen *top_screen() const;
  void click(Widget &w);
  void fire_change(Widget &w);
  void set_slider_from_x(Widget &w, float x);
  void refresh_states();
  void purge_anims(Screen &s);
  void draw_widget(const Widget &w, float parent_alpha, std::vector<DrawCmd> &out) const;
  bool run_builtin(const std::string &ev);
  void out_event(const std::string &ev) { if (emit) emit(ev); }

  std::map<std::string, std::unique_ptr<Screen>> screens_;
  std::vector<std::string> stack_;
  std::vector<Anim> anims_;
  struct Notice {
    std::string text;
    float left;
  };
  std::vector<Notice> notices_;
  float sw_ = 1280, sh_ = 720, rw_ = 1280, rh_ = 720, match_ = 0.5f, user_scale_ = 1.0f;
  Rect safe_;
  bool has_safe_ = false, reduce_motion_ = false, high_contrast_ = false;
  Widget *hover_ = nullptr, *pressed_ = nullptr, *focused_ = nullptr;
  bool dragging_ = false;
  int order_ = 0;
};

}  // namespace fanatic::ui
