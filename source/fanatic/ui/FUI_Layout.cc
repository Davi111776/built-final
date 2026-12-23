/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Formato de texto dos layouts de UI (base do editor de HUD/menus):
 *   screen <nome> layer=N modal=0|1 interactive=0|1 safe=0|1
 *   w <Tipo> <nome> <pai|-> chave=valor ...      (valores com espaço entre aspas)
 */
#include <cstdio>
#include <cstdlib>
#include <sstream>

#include "FUI_UI.h"

namespace fanatic::ui {

static const char *kTypes[] = {"Panel", "Text", "Image", "Button", "ProgressBar", "Crosshair", "Toggle", "Slider"};

static std::string quote(const std::string &s)
{
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') {
      o += '\\';
    }
    o += c == '\n' ? ' ' : c;
  }
  return o + "\"";
}

static std::string f2(float v)
{
  char b[32];
  std::snprintf(b, sizeof b, "%g", v);
  return b;
}
static std::string c4(Color c) { return f2(c.r) + "," + f2(c.g) + "," + f2(c.b) + "," + f2(c.a); }
static std::string v2(Vec2 v) { return f2(v.x) + "," + f2(v.y); }

static void write_widget(const Widget &w, std::ostringstream &o)
{
  if (w.parent) {
    o << "w " << kTypes[(int)w.type] << ' ' << w.name << ' ' << w.parent->name << " amin=" << v2(w.anchor_min)
      << " amax=" << v2(w.anchor_max) << " omin=" << v2(w.offset_min) << " omax=" << v2(w.offset_max)
      << " color=" << c4(w.color) << " bg=" << c4(w.bg) << " fs=" << f2(w.font_size)
      << " scale=" << f2(w.scale) << " align=" << (int)w.align << " fill=" << f2(w.fill)
      << " val=" << f2(w.value) << " vmin=" << f2(w.min_value)
      << " vmax=" << f2(w.max_value) << " checked=" << (int)w.checked << " visible=" << (int)w.visible
      << " enabled=" << (int)w.enabled << " alpha=" << f2(w.alpha);
    if (!w.fill_binding_var.empty()) {
      o << " fillvar=" << quote(w.fill_binding_var) << " fillmin=" << f2(w.fill_binding_min)
        << " fillmax=" << f2(w.fill_binding_max);
    }
    if (!w.text_binding_vars.empty()) {
      std::string vars;
      for (const std::string &var : w.text_binding_vars) {
        if (!vars.empty()) vars += '|';
        vars += var;
      }
      o << " textvars=" << quote(vars) << " textfmt=" << quote(w.text_binding_format);
    }
    if (!w.visible_binding_var.empty()) {
      o << " visiblevar=" << quote(w.visible_binding_var)
        << " visibleinvert=" << (int)w.visible_binding_invert;
    }
    if (w.has_color_below_binding) {
      o << " colorvar=" << quote(w.color_below_binding_var)
        << " colorthreshold=" << f2((float)w.color_below_threshold)
        << " colorbelow=" << c4(w.color_below_color) << " colornormal=" << c4(w.color_below_normal);
    }
    if (!w.text.empty()) o << " text=" << quote(w.text);
    if (!w.image.empty()) o << " image=" << quote(w.image);
    if (!w.click_event.empty()) o << " click=" << quote(w.click_event);
    if (!w.change_event.empty()) o << " change=" << quote(w.change_event);
    if (!w.bind_var.empty()) o << " bindvar=" << quote(w.bind_var);
    static const char *dn[] = {"navup", "navdown", "navleft", "navright"};
    for (int i = 0; i < 4; i++) {
      if (!w.nav[i].empty()) o << ' ' << dn[i] << '=' << quote(w.nav[i]);
    }
    o << '\n';
  }
  for (auto &c : w.children) {
    write_widget(*c, o);
  }
}

std::string UIManager::screen_to_text(const std::string &name) const
{
  auto it = screens_.find(name);
  if (it == screens_.end()) {
    return "";
  }
  const Screen &s = *it->second;
  std::ostringstream o;
  o << "# fanatic ui v1\nscreen " << s.name << " layer=" << s.layer << " modal=" << (int)s.modal
    << " interactive=" << (int)s.interactive << " safe=" << (int)s.use_safe_area << '\n';
  write_widget(*s.root, o);
  return o.str();
}

/* divide em tokens respeitando aspas (valor de chave=\"...\") */
static bool tokenize(const std::string &line, std::vector<std::string> &out)
{
  std::string cur;
  bool in_q = false, any = false;
  for (size_t i = 0; i < line.size(); i++) {
    const char c = line[i];
    if (in_q) {
      if (c == '\\' && i + 1 < line.size()) {
        cur += line[++i];
      }
      else if (c == '"') {
        in_q = false;
      }
      else {
        cur += c;
      }
    }
    else if (c == '"') {
      in_q = true;
      any = true;
    }
    else if (c == ' ' || c == '\t') {
      if (any || !cur.empty()) {
        out.push_back(cur);
        cur.clear();
        any = false;
      }
    }
    else {
      cur += c;
      any = true;
    }
  }
  if (in_q) {
    return false;
  }
  if (any || !cur.empty()) {
    out.push_back(cur);
  }
  return true;
}

static bool pf(const std::string &s, float &v)
{
  char *e = nullptr;
  v = std::strtof(s.c_str(), &e);
  return e && *e == 0 && !s.empty();
}
static bool p2(const std::string &s, Vec2 &v)
{
  const size_t c = s.find(',');
  return c != std::string::npos && pf(s.substr(0, c), v.x) && pf(s.substr(c + 1), v.y);
}
static bool p4(const std::string &s, Color &o)
{
  float v[4];
  size_t a = 0;
  for (int i = 0; i < 4; i++) {
    const size_t c = s.find(',', a);
    if (i < 3 && c == std::string::npos) return false;
    if (!pf(s.substr(a, i < 3 ? c - a : std::string::npos), v[i])) return false;
    a = c + 1;
  }
  o = {v[0], v[1], v[2], v[3]};
  return true;
}

bool UIManager::load_screen_text(const std::string &text, std::string *error)
{
  auto fail = [&](int ln, const std::string &m) {
    if (error) *error = "linha " + std::to_string(ln) + ": " + m;
    return false;
  };
  /* Constrói numa tela temporária e só publica se tudo for válido. */
  std::unique_ptr<Screen> tmp;
  std::istringstream in(text);
  std::string line;
  int ln = 0;
  while (std::getline(in, line)) {
    ln++;
    if (line.empty() || line[0] == '#') continue;
    std::vector<std::string> t;
    if (!tokenize(line, t)) return fail(ln, "aspas não fechadas");
    if (t[0] == "screen") {
      if (t.size() < 2 || tmp) return fail(ln, "'screen' inválido ou repetido");
      tmp = std::make_unique<Screen>();
      tmp->name = t[1];
      tmp->root = std::make_unique<Widget>(WidgetType::Panel, "Root", tmp.get());
      for (size_t i = 2; i < t.size(); i++) {
        const size_t eq = t[i].find('=');
        if (eq == std::string::npos) return fail(ln, "esperado chave=valor");
        const std::string k = t[i].substr(0, eq), v = t[i].substr(eq + 1);
        if (k == "layer") tmp->layer = std::atoi(v.c_str());
        else if (k == "modal") tmp->modal = v == "1";
        else if (k == "interactive") tmp->interactive = v == "1";
        else if (k == "safe") tmp->use_safe_area = v == "1";
        else return fail(ln, "chave desconhecida: " + k);
      }
    }
    else if (t[0] == "w") {
      if (!tmp) return fail(ln, "'w' antes de 'screen'");
      if (t.size() < 4) return fail(ln, "widget incompleto");
      int ty = -1;
      for (int i = 0; i < 8; i++) if (t[1] == kTypes[i]) ty = i;
      if (ty < 0) return fail(ln, "tipo desconhecido: " + t[1]);
      Widget *parent = t[3] == "-" || t[3] == "Root" ? tmp->root.get() : tmp->root->find(t[3]);
      if (!parent) return fail(ln, "pai não encontrado: " + t[3]);
      if (tmp->root->find(t[2])) return fail(ln, "nome duplicado: " + t[2]);
      Widget *w = parent->add((WidgetType)ty, t[2]);
      for (size_t i = 4; i < t.size(); i++) {
        const size_t eq = t[i].find('=');
        if (eq == std::string::npos) return fail(ln, "esperado chave=valor");
        const std::string k = t[i].substr(0, eq), v = t[i].substr(eq + 1);
        bool ok = true;
        float f = 0;
        if (k == "amin") ok = p2(v, w->anchor_min);
        else if (k == "amax") ok = p2(v, w->anchor_max);
        else if (k == "omin") ok = p2(v, w->offset_min);
        else if (k == "omax") ok = p2(v, w->offset_max);
        else if (k == "color") ok = p4(v, w->color);
        else if (k == "bg") ok = p4(v, w->bg);
        else if (k == "fs") ok = pf(v, w->font_size);
        else if (k == "scale") ok = pf(v, w->scale);
        else if (k == "align") { ok = pf(v, f) && f >= 0 && f <= 2; w->align = (TextAlign)(int)f; }
        else if (k == "fill") ok = pf(v, w->fill);
        else if (k == "val") ok = pf(v, w->value);
        else if (k == "vmin") ok = pf(v, w->min_value);
        else if (k == "vmax") ok = pf(v, w->max_value);
        else if (k == "checked") w->checked = v == "1";
        else if (k == "visible") w->visible = v == "1";
        else if (k == "enabled") w->enabled = v == "1";
        else if (k == "alpha") ok = pf(v, w->alpha);
        else if (k == "text") w->text = v;
        else if (k == "image") w->image = v;
        else if (k == "click") w->click_event = v;
        else if (k == "change") w->change_event = v;
        else if (k == "bindvar") w->bind_var = v;
        else if (k == "fillvar") w->fill_binding_var = v;
        else if (k == "fillmin") ok = pf(v, w->fill_binding_min);
        else if (k == "fillmax") ok = pf(v, w->fill_binding_max);
        else if (k == "textvars") {
          size_t start = 0;
          while (start <= v.size()) {
            const size_t end = v.find('|', start);
            const std::string var = v.substr(start, end == std::string::npos ? end : end - start);
            if (var.empty() || w->text_binding_vars.size() == 10) {
              ok = false;
              break;
            }
            w->text_binding_vars.push_back(var);
            if (end == std::string::npos) break;
            start = end + 1;
          }
        }
        else if (k == "textfmt") w->text_binding_format = v;
        else if (k == "visiblevar") w->visible_binding_var = v;
        else if (k == "visibleinvert") {
          ok = (v == "0" || v == "1");
          w->visible_binding_invert = v == "1";
        }
        else if (k == "colorvar") w->color_below_binding_var = v;
        else if (k == "colorthreshold") {
          ok = pf(v, f);
          w->color_below_threshold = f;
        }
        else if (k == "colorbelow") {
          ok = p4(v, w->color_below_color);
          w->has_color_below_binding = ok;
        }
        else if (k == "colornormal") ok = p4(v, w->color_below_normal);
        else if (k == "navup") w->nav[0] = v;
        else if (k == "navdown") w->nav[1] = v;
        else if (k == "navleft") w->nav[2] = v;
        else if (k == "navright") w->nav[3] = v;
        else return fail(ln, "chave desconhecida: " + k);
        if (!ok) return fail(ln, "valor inválido em " + k);
      }
      if ((!w->fill_binding_var.empty() && w->fill_binding_min == w->fill_binding_max) ||
          (!w->text_binding_vars.empty() && w->text_binding_format.empty()) ||
          (w->has_color_below_binding && w->color_below_binding_var.empty()) ||
          (!w->has_color_below_binding && !w->color_below_binding_var.empty()) ||
          (!w->bind_var.empty() && w->type != WidgetType::Slider && w->type != WidgetType::Toggle)) {
        return fail(ln, "binding inválido no widget " + w->name);
      }
    }
    else {
      return fail(ln, "comando desconhecido: " + t[0]);
    }
  }
  if (!tmp) return fail(0, "sem 'screen'");
  /* Publica: substitui a tela de mesmo nome (preservando visibilidade). */
  const std::string name = tmp->name;
  const bool was_visible = is_visible(name);
  remove_screen(name);
  Screen *s = create_screen(name, tmp->layer, tmp->modal, tmp->interactive);
  s->use_safe_area = tmp->use_safe_area;
  s->root = std::move(tmp->root);
  std::vector<Widget *> st{s->root.get()};
  std::vector<Widget *> widgets;
  while (!st.empty()) { /* reaponta para a tela definitiva */
    Widget *w = st.back();
    st.pop_back();
    w->screen = s;
    widgets.push_back(w);
    for (auto &c : w->children) st.push_back(c.get());
  }
  for (Widget *w : widgets) {
    if (!w->fill_binding_var.empty()) {
      bind_fill(name, w->name, w->fill_binding_var, w->fill_binding_min, w->fill_binding_max);
    }
    if (!w->text_binding_vars.empty()) {
      bind_text(name, w->name, w->text_binding_vars, w->text_binding_format);
    }
    if (!w->visible_binding_var.empty()) {
      bind_visible(name, w->name, w->visible_binding_var, w->visible_binding_invert);
    }
    if (w->has_color_below_binding) {
      w->color = w->color_below_normal;
      bind_color_below(name, w->name, w->color_below_binding_var, w->color_below_threshold, w->color_below_color);
    }
    if (!w->bind_var.empty()) {
      bind_value(name, w->name, w->bind_var);
    }
  }
  if (was_visible) show(name);
  return true;
}

}  // namespace fanatic::ui
