/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "FUI_UI.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace fanatic::ui {

using runtime::apply_ease;
using runtime::clampf;
using runtime::lerpf;

std::string Value::str() const
{
  if (is_text) {
    return s;
  }
  char b[48];
  if (std::fabs(n - std::round(n)) < 1e-9) {
    std::snprintf(b, sizeof b, "%lld", (long long)std::llround(n));
  }
  else {
    std::snprintf(b, sizeof b, "%.2f", n);
  }
  return b;
}

/* ----------------------------------------------------------------- VarStore */

void VarStore::set(const std::string &name, const Value &v)
{
  auto it = vars_.find(name);
  if (it != vars_.end() && it->second == v) {
    return; /* sem mudança → sem notificação (nada de polling) */
  }
  vars_[name] = v;
  std::vector<Sub> snap;
  for (const Sub &s : subs_) {
    if (s.name == name) {
      snap.push_back(s);
    }
  }
  for (const Sub &s : snap) {
    s.cb(v);
  }
}
Value VarStore::get(const std::string &n) const
{
  auto it = vars_.find(n);
  return it == vars_.end() ? Value() : it->second;
}
double VarStore::number(const std::string &n, double def) const
{
  auto it = vars_.find(n);
  return it == vars_.end() || it->second.is_text ? def : it->second.n;
}
int VarStore::subscribe(const std::string &name, std::function<void(const Value &)> cb)
{
  subs_.push_back({next_, name, std::move(cb)});
  return next_++;
}
void VarStore::unsubscribe(int t)
{
  subs_.erase(std::remove_if(subs_.begin(), subs_.end(), [t](const Sub &s) { return s.token == t; }), subs_.end());
}

/* ------------------------------------------------------------------- Widget */

Widget *Widget::add(WidgetType t, const std::string &n)
{
  children.push_back(std::make_unique<Widget>(t, n, screen));
  Widget *w = children.back().get();
  w->parent = this;
  switch (t) { /* aparência padrão */
    case WidgetType::Button: w->bg = {0.18f, 0.18f, 0.24f, 0.92f}; w->font_size = 28; break;
    case WidgetType::Toggle: w->align = TextAlign::Left; break;
    case WidgetType::Slider: w->max_value = 1; break;
    case WidgetType::ProgressBar: w->bg = {0, 0, 0, 0.55f}; w->color = {0.85f, 0.2f, 0.2f, 1}; break;
    case WidgetType::Crosshair: w->set_fixed({0.5f, 0.5f}, {0.5f, 0.5f}, {0, 0}, {24, 24}); break;
    default: break;
  }
  return w;
}

Widget *Widget::find(const std::string &n)
{
  if (name == n) {
    return this;
  }
  for (auto &c : children) {
    if (Widget *f = c->find(n)) {
      return f;
    }
  }
  return nullptr;
}

void Widget::set_fixed(Vec2 a, Vec2 pivot, Vec2 pos, Vec2 size)
{
  anchor_min = anchor_max = a;
  offset_min = {pos.x - pivot.x * size.x, pos.y - pivot.y * size.y};
  offset_max = {offset_min.x + size.x, offset_min.y + size.y};
}
void Widget::set_stretch(float l, float t, float r, float b)
{
  anchor_min = {0, 0};
  anchor_max = {1, 1};
  offset_min = {l, t};
  offset_max = {-r, -b};
}
bool Widget::effectively_visible() const
{
  for (const Widget *w = this; w; w = w->parent) {
    if (!w->visible) {
      return false;
    }
  }
  return true;
}
bool Widget::focusable() const
{
  return (type == WidgetType::Button || type == WidgetType::Toggle || type == WidgetType::Slider) && enabled &&
         effectively_visible();
}

/* ------------------------------------------------------------------- Telas */

Screen *UIManager::create_screen(const std::string &name, int layer, bool modal, bool interactive)
{
  if (name.empty() || screens_.count(name)) {
    return nullptr;
  }
  auto s = std::make_unique<Screen>();
  s->name = name;
  s->layer = layer;
  s->modal = modal;
  s->interactive = interactive;
  s->root = std::make_unique<Widget>(WidgetType::Panel, "Root", s.get());
  Screen *p = s.get();
  screens_[name] = std::move(s);
  return p;
}
Screen *UIManager::screen(const std::string &n)
{
  auto it = screens_.find(n);
  return it == screens_.end() ? nullptr : it->second.get();
}

void UIManager::purge_anims(Screen &s)
{
  anims_.erase(std::remove_if(anims_.begin(), anims_.end(), [&](const Anim &a) { return a.w->screen == &s; }),
               anims_.end());
}

bool UIManager::remove_screen(const std::string &name)
{
  Screen *s = screen(name);
  if (!s) {
    return false;
  }
  hide(name);
  for (int t : s->var_tokens) {
    vars.unsubscribe(t);
  }
  purge_anims(*s);
  if ((hover_ && hover_->screen == s) || (pressed_ && pressed_->screen == s)) {
    hover_ = pressed_ = nullptr;
  }
  if (focused_ && focused_->screen == s) {
    focused_ = nullptr;
  }
  stack_.erase(std::remove(stack_.begin(), stack_.end(), name), stack_.end());
  screens_.erase(name);
  return true;
}

bool UIManager::remove_widget(const std::string &screen_name, const std::string &widget_name)
{
  Screen *s = screen(screen_name);
  Widget *target = s ? s->root->find(widget_name) : nullptr;
  if (!target || !target->parent) {
    return false;
  }

  std::vector<Widget *> subtree{target};
  for (size_t i = 0; i < subtree.size(); i++) {
    for (const auto &child : subtree[i]->children) {
      subtree.push_back(child.get());
    }
    for (int token : subtree[i]->binding_tokens) {
      vars.unsubscribe(token);
      s->var_tokens.erase(std::remove(s->var_tokens.begin(), s->var_tokens.end(), token), s->var_tokens.end());
    }
    anims_.erase(std::remove_if(anims_.begin(), anims_.end(), [&](const Anim &anim) {
                   return anim.w == subtree[i];
                 }),
                 anims_.end());
    if (hover_ == subtree[i]) hover_ = nullptr;
    if (pressed_ == subtree[i]) {
      pressed_ = nullptr;
      dragging_ = false;
    }
    if (focused_ == subtree[i]) focused_ = nullptr;
  }

  Widget *parent = target->parent;
  parent->children.erase(std::remove_if(parent->children.begin(),
                                        parent->children.end(),
                                        [target](const std::unique_ptr<Widget> &child) {
                                          return child.get() == target;
                                        }),
                         parent->children.end());
  return true;
}

bool UIManager::show(const std::string &name)
{
  Screen *s = screen(name);
  if (!s) {
    return false;
  }
  if (!s->visible) {
    s->visible = true;
    s->order = ++order_;
    if (s->interactive) {
      layout_all();
      Widget *f = s->last_focus.empty() ? nullptr : s->root->find(s->last_focus);
      if (!f || !f->focusable()) {
        auto list = focusables(*s);
        f = list.empty() ? nullptr : list.front();
      }
      if (f && (s->modal || !focused_)) {
        focused_ = f;
      }
    }
  }
  return true;
}

bool UIManager::hide(const std::string &name)
{
  Screen *s = screen(name);
  if (!s) {
    return false;
  }
  s->visible = false;
  if (focused_ && focused_->screen == s) {
    s->last_focus = focused_->name;
    focused_ = nullptr;
  }
  if (hover_ && hover_->screen == s) {
    hover_ = nullptr;
  }
  if (pressed_ && pressed_->screen == s) {
    pressed_ = nullptr;
    dragging_ = false;
  }
  stack_.erase(std::remove(stack_.begin(), stack_.end(), name), stack_.end());
  return true;
}

bool UIManager::is_visible(const std::string &n) const
{
  auto it = screens_.find(n);
  return it != screens_.end() && it->second->visible;
}

bool UIManager::goto_screen(const std::string &name)
{
  if (!screen(name)) {
    return false;
  }
  if (!stack_.empty() && stack_.back() != name) {
    Screen *cur = screen(stack_.back());
    if (cur) {
      cur->visible = false;
      if (focused_ && focused_->screen == cur) {
        cur->last_focus = focused_->name;
        focused_ = nullptr;
      }
    }
  }
  stack_.erase(std::remove(stack_.begin(), stack_.end(), name), stack_.end());
  stack_.push_back(name);
  show(name);
  return true;
}

bool UIManager::back()
{
  if (stack_.size() < 2) {
    return false;
  }
  const std::string cur = stack_.back();
  stack_.pop_back();
  if (Screen *s = screen(cur)) {
    s->visible = false;
    if (focused_ && focused_->screen == s) {
      focused_ = nullptr;
    }
  }
  show(stack_.back());
  return true;
}

void UIManager::close_menus()
{
  const std::vector<std::string> names = stack_;
  for (const std::string &n : names) {
    hide(n);
  }
  stack_.clear();
}

/* --------------------------------------------------------------- Layout */

float UIManager::ui_scale() const
{
  float base = 1.0f;
  if (rw_ > 0 && rh_ > 0 && sw_ > 0 && sh_ > 0) {
    base = std::exp(lerpf(std::log(sw_ / rw_), std::log(sh_ / rh_), match_));
  }
  return base * user_scale_;
}

static void layout_rec(Widget &w, const Rect &pr, float s)
{
  const float x0 = pr.x + w.anchor_min.x * pr.w + w.offset_min.x * s;
  const float y0 = pr.y + w.anchor_min.y * pr.h + w.offset_min.y * s;
  const float x1 = pr.x + w.anchor_max.x * pr.w + w.offset_max.x * s;
  const float y1 = pr.y + w.anchor_max.y * pr.h + w.offset_max.y * s;
  w.rect = {x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
  for (auto &c : w.children) {
    layout_rec(*c, w.rect, s);
  }
}

void UIManager::layout_all()
{
  const float s = ui_scale();
  for (auto &kv : screens_) {
    Screen &sc = *kv.second;
    Rect full{0, 0, sw_, sh_};
    Rect area = (sc.use_safe_area && has_safe_) ? safe_ : full;
    sc.root->anchor_min = {0, 0};
    sc.root->anchor_max = {1, 1};
    sc.root->offset_min = sc.root->offset_max = {0, 0};
    layout_rec(*sc.root, area, s);
  }
}

std::vector<Screen *> UIManager::active_screens(bool only_interactive) const
{
  std::vector<Screen *> v;
  for (auto &kv : screens_) {
    if (kv.second->visible && (!only_interactive || kv.second->interactive)) {
      v.push_back(kv.second.get());
    }
  }
  std::sort(v.begin(), v.end(), [](Screen *a, Screen *b) {
    return a->layer != b->layer ? a->layer > b->layer : a->order > b->order;
  });
  return v; /* topo primeiro */
}

Screen *UIManager::top_screen() const
{
  for (Screen *s : active_screens(true)) {
    return s;
  }
  return nullptr;
}

std::vector<Widget *> UIManager::focusables(Screen &s) const
{
  std::vector<Widget *> out;
  std::vector<Widget *> st{s.root.get()};
  while (!st.empty()) { /* ordem de declaração */
    Widget *w = st.back();
    st.pop_back();
    if (w->focusable()) {
      out.push_back(w);
    }
    for (size_t i = w->children.size(); i-- > 0;) {
      st.push_back(w->children[i].get());
    }
  }
  return out;
}

/* ------------------------------------------------------------ Bindings */

bool UIManager::bind_fill(const std::string &scr, const std::string &wn, const std::string &var, float vmin, float vmax)
{
  Screen *s = screen(scr);
  Widget *w = s ? s->root->find(wn) : nullptr;
  if (!w || vmax == vmin) {
    return false;
  }
  w->fill_binding_var = var;
  w->fill_binding_min = vmin;
  w->fill_binding_max = vmax;
  auto apply = [this, w, vmin, vmax](const Value &v) {
    const float f = clampf((float)(v.n - vmin) / (vmax - vmin), 0.0f, 1.0f);
    animate(*w, AnimProp::Fill, f, 0.12f, Ease::EaseOut);
  };
  const int token = vars.subscribe(var, apply);
  s->var_tokens.push_back(token);
  w->binding_tokens.push_back(token);
  if (vars.has(var)) {
    w->fill = clampf((float)(vars.number(var) - vmin) / (vmax - vmin), 0.0f, 1.0f);
  }
  return true;
}

static std::string format_text(const std::string &fmt, const std::vector<std::string> &vals)
{
  std::string out;
  for (size_t i = 0; i < fmt.size(); i++) {
    if (fmt[i] == '{' && i + 2 < fmt.size() + 0 && fmt[i + 2] == '}' && isdigit((unsigned char)fmt[i + 1])) {
      const size_t k = fmt[i + 1] - '0';
      if (k < vals.size()) {
        out += vals[k];
      }
      i += 2;
    }
    else {
      out += fmt[i];
    }
  }
  return out;
}

bool UIManager::bind_text(const std::string &scr, const std::string &wn, const std::vector<std::string> &vs,
                          const std::string &fmt)
{
  Screen *s = screen(scr);
  Widget *w = s ? s->root->find(wn) : nullptr;
  if (!w || vs.empty() || vs.size() > 10) {
    return false;
  }
  w->text_binding_vars = vs;
  w->text_binding_format = fmt;
  auto apply = [this, w, vs, fmt](const Value &) {
    std::vector<std::string> vals;
    for (const std::string &v : vs) {
      vals.push_back(vars.get(v).str());
    }
    w->text = format_text(fmt, vals);
  };
  for (const std::string &v : vs) {
    const int token = vars.subscribe(v, apply);
    s->var_tokens.push_back(token);
    w->binding_tokens.push_back(token);
  }
  apply(Value());
  return true;
}

bool UIManager::bind_visible(const std::string &scr, const std::string &wn, const std::string &var, bool invert)
{
  Screen *s = screen(scr);
  Widget *w = s ? s->root->find(wn) : nullptr;
  if (!w) {
    return false;
  }
  w->visible_binding_var = var;
  w->visible_binding_invert = invert;
  const int token = vars.subscribe(var, [w, invert](const Value &v) { w->visible = v.truthy() != invert; });
  s->var_tokens.push_back(token);
  w->binding_tokens.push_back(token);
  w->visible = vars.get(var).truthy() != invert;
  return true;
}

bool UIManager::bind_color_below(const std::string &scr, const std::string &wn, const std::string &var,
                                 double threshold, Color below)
{
  Screen *s = screen(scr);
  Widget *w = s ? s->root->find(wn) : nullptr;
  if (!w) {
    return false;
  }
  w->color_below_binding_var = var;
  w->color_below_threshold = threshold;
  w->color_below_color = below;
  w->color_below_normal = w->color;
  w->has_color_below_binding = true;
  const Color normal = w->color;
  auto apply = [w, threshold, below, normal](const Value &v) { w->color = v.n < threshold ? below : normal; };
  const int token = vars.subscribe(var, apply);
  s->var_tokens.push_back(token);
  w->binding_tokens.push_back(token);
  if (vars.has(var)) {
    apply(vars.get(var));
  }
  return true;
}

bool UIManager::bind_value(const std::string &scr, const std::string &wn, const std::string &var)
{
  Screen *s = screen(scr);
  Widget *w = s ? s->root->find(wn) : nullptr;
  if (!w || (w->type != WidgetType::Slider && w->type != WidgetType::Toggle)) {
    return false;
  }
  w->bind_var = var;
  auto apply = [w](const Value &v) {
    if (w->type == WidgetType::Slider) {
      w->value = clampf((float)v.n, w->min_value, w->max_value);
    }
    else {
      w->checked = v.truthy();
    }
  };
  const int token = vars.subscribe(var, apply);
  s->var_tokens.push_back(token);
  w->binding_tokens.push_back(token);
  if (vars.has(var)) {
    apply(vars.get(var));
  }
  return true;
}

/* ----------------------------------------------------- Animação/notificações */

static float get_prop(const Widget &w, AnimProp p)
{
  switch (p) {
    case AnimProp::Alpha: return w.alpha;
    case AnimProp::Scale: return w.scale;
    case AnimProp::OffsetX: return w.offset_min.x;
    case AnimProp::OffsetY: return w.offset_min.y;
    default: return w.fill;
  }
}
static void set_prop(Widget &w, AnimProp p, float v)
{
  switch (p) {
    case AnimProp::Alpha: w.alpha = v; break;
    case AnimProp::Scale: w.scale = v; break;
    case AnimProp::OffsetX: { const float d = v - w.offset_min.x; w.offset_min.x += d; w.offset_max.x += d; break; }
    case AnimProp::OffsetY: { const float d = v - w.offset_min.y; w.offset_min.y += d; w.offset_max.y += d; break; }
    default: w.fill = v; break;
  }
}

void UIManager::animate(Widget &w, AnimProp p, float to, float dur, Ease e)
{
  anims_.erase(std::remove_if(anims_.begin(), anims_.end(), [&](const Anim &a) { return a.w == &w && a.p == p; }),
               anims_.end());
  if (reduce_motion_ || dur <= 0.0f) {
    set_prop(w, p, to);
    return;
  }
  anims_.push_back({&w, p, get_prop(w, p), to, 0.0f, dur, e});
}

void UIManager::notify(const std::string &text, float seconds)
{
  notices_.push_back({text, seconds});
  if (notices_.size() > 4) {
    notices_.erase(notices_.begin());
  }
}

/* ---------------------------------------------------------------- Entrada */

Widget *UIManager::hit_test(Vec2 p) const
{
  for (Screen *s : active_screens(true)) {
    std::vector<Widget *> st{s->root.get()}, all;
    while (!st.empty()) {
      Widget *w = st.back();
      st.pop_back();
      all.push_back(w);
      for (auto &c : w->children) {
        st.push_back(c.get());
      }
    }
    for (size_t i = all.size(); i-- > 0;) { /* mais "em cima" primeiro */
      if (all[i]->focusable() && all[i]->rect.contains(p)) {
        return all[i];
      }
    }
    if (s->modal) {
      return nullptr;
    }
  }
  return nullptr;
}

void UIManager::set_slider_from_x(Widget &w, float x)
{
  const float t = w.rect.w > 0 ? clampf((x - w.rect.x) / w.rect.w, 0.0f, 1.0f) : 0.0f;
  const float v = w.min_value + t * (w.max_value - w.min_value);
  if (v != w.value) {
    w.value = v;
    fire_change(w);
  }
}

void UIManager::pointer_move(Vec2 p)
{
  layout_all();
  hover_ = hit_test(p);
  if (dragging_ && pressed_ && pressed_->type == WidgetType::Slider) {
    set_slider_from_x(*pressed_, p.x);
  }
}
void UIManager::pointer_down(Vec2 p)
{
  pointer_move(p);
  pressed_ = hover_;
  if (pressed_) {
    focused_ = pressed_;
    if (pressed_->type == WidgetType::Slider) {
      dragging_ = true;
      set_slider_from_x(*pressed_, p.x);
    }
  }
}
void UIManager::pointer_up(Vec2 p)
{
  pointer_move(p);
  Widget *w = pressed_;
  pressed_ = nullptr;
  dragging_ = false;
  if (w && w == hover_ && w->type != WidgetType::Slider) {
    click(*w);
  }
}

void UIManager::fire_change(Widget &w)
{
  if (!w.bind_var.empty()) {
    vars.set(w.bind_var, w.type == WidgetType::Toggle ? Value::num(w.checked ? 1 : 0) : Value::num(w.value));
  }
  if (w.on_change) {
    w.on_change(w);
  }
  if (!w.change_event.empty()) {
    out_event(w.change_event);
  }
}

bool UIManager::run_builtin(const std::string &ev)
{
  if (ev.rfind("goto:", 0) == 0) { goto_screen(ev.substr(5)); return true; }
  if (ev.rfind("show:", 0) == 0) { show(ev.substr(5)); return true; }
  if (ev.rfind("hide:", 0) == 0) { hide(ev.substr(5)); return true; }
  if (ev == "back") { back(); return true; }
  return false;
}

void UIManager::click(Widget &w)
{
  if (!w.enabled) {
    return;
  }
  if (w.type == WidgetType::Toggle) {
    w.checked = !w.checked;
    fire_change(w);
    return;
  }
  if (w.type != WidgetType::Button) {
    return;
  }
  if (w.on_click) {
    w.on_click(w);
  }
  out_event("ui:click:" + w.screen->name + "." + w.name);
  if (!w.click_event.empty() && !run_builtin(w.click_event)) {
    out_event(w.click_event);
  }
}

void UIManager::focus(Widget *w)
{
  if (!w || w->focusable()) {
    focused_ = w;
  }
}

void UIManager::navigate(Dir d)
{
  Screen *s = top_screen();
  if (!s) {
    return;
  }
  layout_all();
  auto list = focusables(*s);
  if (list.empty()) {
    return;
  }
  if (!focused_ || focused_->screen != s || !focused_->focusable()) {
    focused_ = list.front();
    return;
  }
  Widget *cur = focused_;
  if (cur->type == WidgetType::Slider && (d == Dir::Left || d == Dir::Right)) {
    const float step = (cur->max_value - cur->min_value) * 0.05f * (d == Dir::Right ? 1 : -1);
    const float v = clampf(cur->value + step, cur->min_value, cur->max_value);
    if (v != cur->value) {
      cur->value = v;
      fire_change(*cur);
    }
    return;
  }
  const std::string &ov = cur->nav[(int)d];
  if (!ov.empty()) {
    if (Widget *t = s->root->find(ov)) {
      focus(t);
      return;
    }
  }
  const Vec2 c = cur->rect.center();
  Widget *best = nullptr;
  float best_score = 1e30f;
  for (Widget *w : list) {
    if (w == cur) {
      continue;
    }
    const Vec2 q = w->rect.center();
    const float dx = q.x - c.x, dy = q.y - c.y;
    float along = 0, perp = 0;
    switch (d) {
      case Dir::Up: along = -dy; perp = std::fabs(dx); break;
      case Dir::Down: along = dy; perp = std::fabs(dx); break;
      case Dir::Left: along = -dx; perp = std::fabs(dy); break;
      default: along = dx; perp = std::fabs(dy); break;
    }
    if (along <= 1e-3f) {
      continue;
    }
    const float score = along + 2.0f * perp;
    if (score < best_score) {
      best_score = score;
      best = w;
    }
  }
  if (best) {
    focused_ = best;
  }
}

void UIManager::accept()
{
  if (focused_ && focused_->focusable()) {
    click(*focused_);
  }
}

void UIManager::cancel()
{
  Screen *s = top_screen();
  if (!s) {
    return;
  }
  if (!back()) {
    out_event("ui:cancel:" + s->name);
  }
}

void UIManager::define_ui_actions(runtime::InputManager &in)
{
  using runtime::Binding;
  using runtime::Device;
  struct B { const char *a; Device d; int c; };
  /* Códigos: teclas 1001-1004 = setas; gamepad estilo SDL (A=0, B=1, D-Pad 11-14). */
  const B defs[] = {
      {"UIUp", Device::Key, 1001}, {"UIUp", Device::Key, 'W'}, {"UIUp", Device::GamepadButton, 11},
      {"UIDown", Device::Key, 1002}, {"UIDown", Device::Key, 'S'}, {"UIDown", Device::GamepadButton, 12},
      {"UILeft", Device::Key, 1003}, {"UILeft", Device::Key, 'A'}, {"UILeft", Device::GamepadButton, 13},
      {"UIRight", Device::Key, 1004}, {"UIRight", Device::Key, 'D'}, {"UIRight", Device::GamepadButton, 14},
      {"UIAccept", Device::Key, 13}, {"UIAccept", Device::Key, 32}, {"UIAccept", Device::GamepadButton, 0},
      {"UICancel", Device::Key, 27}, {"UICancel", Device::GamepadButton, 1},
  };
  for (const B &b : defs) {
    in.define_action(b.a);
    bool dup = false;
    for (const Binding &x : *in.bindings(b.a)) {
      dup |= (x.device == b.d && x.code == b.c);
    }
    if (!dup) {
      in.bind(b.a, {b.d, b.c, 1.0f});
    }
  }
}

void UIManager::process_input(const runtime::InputManager &in)
{
  if (in.pressed("UIUp")) navigate(Dir::Up);
  if (in.pressed("UIDown")) navigate(Dir::Down);
  if (in.pressed("UILeft")) navigate(Dir::Left);
  if (in.pressed("UIRight")) navigate(Dir::Right);
  if (in.pressed("UIAccept")) accept();
  if (in.pressed("UICancel")) cancel();
}

/* ------------------------------------------------------------------ Update */

void UIManager::refresh_states()
{
  for (auto &kv : screens_) {
    std::vector<Widget *> st{kv.second->root.get()};
    while (!st.empty()) {
      Widget *w = st.back();
      st.pop_back();
      for (auto &c : w->children) {
        st.push_back(c.get());
      }
      if (w->type != WidgetType::Button && w->type != WidgetType::Toggle && w->type != WidgetType::Slider) {
        continue;
      }
      VisualState ns = !w->enabled ? VisualState::Disabled
                     : (w == pressed_) ? VisualState::Pressed
                     : (w == hover_) ? VisualState::Hover
                     : (w == focused_) ? VisualState::Focused : VisualState::Normal;
      if (ns != w->state) {
        w->state = ns;
        const bool hot = ns == VisualState::Hover || ns == VisualState::Focused;
        animate(*w, AnimProp::Scale, hot ? w->hover_scale : 1.0f, 0.1f, Ease::EaseOut);
      }
    }
  }
}

void UIManager::update(float dt)
{
  for (size_t i = 0; i < anims_.size();) {
    Anim &a = anims_[i];
    a.t += dt;
    const float u = clampf(a.t / a.dur, 0.0f, 1.0f);
    set_prop(*a.w, a.p, lerpf(a.from, a.to, apply_ease(a.e, u)));
    if (u >= 1.0f) {
      anims_.erase(anims_.begin() + i);
    }
    else {
      i++;
    }
  }
  for (size_t i = 0; i < notices_.size();) {
    notices_[i].left -= dt;
    if (notices_[i].left <= 0) {
      notices_.erase(notices_.begin() + i);
    }
    else {
      i++;
    }
  }
  layout_all();
  refresh_states();
}

/* ---------------------------------------------------------------- Desenho */

static Color tint_for(const Widget &w, Color c)
{
  switch (w.state) {
    case VisualState::Hover: case VisualState::Focused:
      return {std::min(1.0f, c.r * 1.2f + 0.05f), std::min(1.0f, c.g * 1.2f + 0.05f), std::min(1.0f, c.b * 1.2f + 0.05f), c.a};
    case VisualState::Pressed: return {c.r * 0.7f, c.g * 0.7f, c.b * 0.7f, c.a};
    case VisualState::Disabled: return {c.r, c.g, c.b, c.a * 0.4f};
    default: return c;
  }
}

void UIManager::draw_widget(const Widget &w, float pa, std::vector<DrawCmd> &out) const
{
  if (!w.visible) {
    return;
  }
  const float a = pa * w.alpha;
  auto push = [&](DrawCmd::Kind k, Rect r, Color c, const std::string &t = "", float fs = 0, TextAlign al = TextAlign::Center) {
    c.a *= a;
    DrawCmd d;
    d.kind = k; d.rect = r; d.color = c; d.text = t; d.font_size = fs; d.align = al;
    out.push_back(d);
  };
  Rect r = w.rect;
  if (w.scale != 1.0f) {
    const Vec2 c = r.center();
    r = {c.x - r.w * w.scale * 0.5f, c.y - r.h * w.scale * 0.5f, r.w * w.scale, r.h * w.scale};
  }
  const float s = ui_scale();
  Color bg = w.bg;
  if (high_contrast_ && bg.a > 0.0f) {
    bg.a = std::max(bg.a, 0.9f);
  }
  switch (w.type) {
    case WidgetType::Panel:
      if (bg.a > 0) push(DrawCmd::FillRect, r, bg);
      break;
    case WidgetType::Text:
      push(DrawCmd::Text, r, w.color, w.text, w.font_size * s, w.align);
      break;
    case WidgetType::Image:
      push(DrawCmd::Image, r, w.color, w.image);
      break;
    case WidgetType::Button:
      push(DrawCmd::FillRect, r, tint_for(w, bg));
      push(DrawCmd::Text, r, tint_for(w, w.color), w.text, w.font_size * s, TextAlign::Center);
      break;
    case WidgetType::ProgressBar:
      push(DrawCmd::FillRect, r, bg);
      push(DrawCmd::FillRect, {r.x, r.y, r.w * clampf(w.fill, 0, 1), r.h}, w.color);
      break;
    case WidgetType::Crosshair: {
      const Vec2 c = r.center();
      const float t = std::max(2.0f, 2.0f * s), len = r.w * 0.3f, gap = r.w * 0.15f;
      push(DrawCmd::FillRect, {c.x - t / 2, c.y - t / 2, t, t}, w.color);
      push(DrawCmd::FillRect, {c.x - gap - len, c.y - t / 2, len, t}, w.color);
      push(DrawCmd::FillRect, {c.x + gap, c.y - t / 2, len, t}, w.color);
      push(DrawCmd::FillRect, {c.x - t / 2, c.y - gap - len, t, len}, w.color);
      push(DrawCmd::FillRect, {c.x - t / 2, c.y + gap, t, len}, w.color);
      break;
    }
    case WidgetType::Toggle: {
      const float bx = std::min(r.h, 32.0f * s);
      push(DrawCmd::Text, {r.x, r.y, r.w - bx - 8 * s, r.h}, tint_for(w, w.color), w.text, w.font_size * s, w.align);
      Rect box{r.x + r.w - bx, r.y + (r.h - bx) / 2, bx, bx};
      push(DrawCmd::FillRect, box, tint_for(w, w.bg.a > 0 ? w.bg : Color{0.2f, 0.2f, 0.25f, 0.9f}));
      if (w.checked) {
        push(DrawCmd::FillRect, {box.x + bx * 0.25f, box.y + bx * 0.25f, bx * 0.5f, bx * 0.5f}, w.color);
      }
      break;
    }
    case WidgetType::Slider: {
      const float t = clampf((w.value - w.min_value) / std::max(1e-6f, w.max_value - w.min_value), 0, 1);
      const float th = std::max(4.0f, r.h * 0.2f);
      push(DrawCmd::FillRect, {r.x, r.y + (r.h - th) / 2, r.w, th}, tint_for(w, w.bg.a > 0 ? w.bg : Color{0.2f, 0.2f, 0.25f, 0.9f}));
      push(DrawCmd::FillRect, {r.x, r.y + (r.h - th) / 2, r.w * t, th}, w.color);
      push(DrawCmd::FillRect, {r.x + r.w * t - r.h * 0.2f, r.y + r.h * 0.1f, r.h * 0.4f, r.h * 0.8f}, tint_for(w, {1, 1, 1, 1}));
      break;
    }
  }
  if (&w == focused_ && w.focusable()) {
    push(DrawCmd::Outline, {r.x - 3, r.y - 3, r.w + 6, r.h + 6}, {1, 1, 1, 1});
  }
  for (auto &c : w.children) {
    draw_widget(*c, a, out);
  }
}

std::vector<DrawCmd> UIManager::build_draw_list()
{
  layout_all();
  std::vector<DrawCmd> out;
  auto scr = active_screens(false);
  for (size_t i = scr.size(); i-- > 0;) { /* de baixo para cima */
    draw_widget(*scr[i]->root, 1.0f, out);
  }
  const float s = ui_scale();
  const Rect area = has_safe_ ? safe_ : Rect{0, 0, sw_, sh_};
  float y = area.y + 24 * s;
  for (const Notice &n : notices_) {
    DrawCmd d;
    d.kind = DrawCmd::Text;
    d.rect = {area.x, y, area.w, 28 * s};
    d.color = {1, 1, 1, clampf(n.left / 0.5f, 0.0f, 1.0f)};
    d.text = n.text;
    d.font_size = 22 * s;
    out.push_back(d);
    y += 30 * s;
  }
  return out;
}

}  // namespace fanatic::ui
