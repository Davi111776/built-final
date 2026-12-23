/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "KX_FanaticScene.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "BKE_main.h"
#include "BLI_path_util.h"
#include "BLI_string.h"
#include "DNA_scene_types.h"

#include "BL_Converter.h"
#include "EXP_BoolValue.h"
#include "EXP_FloatValue.h"
#include "EXP_IntValue.h"
#include "EXP_StringValue.h"
#include "KX_Camera.h"
#include "KX_FanaticAudio.h"
#include "KX_GameObject.h"
#include "KX_Globals.h"
#include "KX_KetsjiEngine.h"
#include "KX_Scene.h"

namespace frt = fanatic::runtime;
namespace fsv = fanatic::save;

static const char *const kStats[] = {"Health", "Stamina", "Ammo", "MagSize", "Coins", "Score"};

static std::string text(KX_GameObject *o, const char *name)
{
  EXP_Value *p = o->GetProperty(name);
  return p ? p->GetText() : std::string();
}

static float number(KX_GameObject *o, const char *name, float def)
{
  EXP_Value *p = o->GetProperty(name);
  return p ? float(p->GetNumber()) : def;
}

static bool flag(KX_GameObject *o, const char *name, bool def = false)
{
  return number(o, name, def ? 1.0f : 0.0f) != 0.0f;
}

static frt::Vec3 to_vec(const MT_Vector3 &v)
{
  return {float(v.x()), float(v.y()), float(v.z())};
}

/* ------------------------------------------------ Propriedades e transform */

static fsv::Value prop_value(EXP_Value *p)
{
  switch (p->GetValueType()) {
    case VALUE_INT_TYPE: return fsv::Value((long long)p->GetNumber());
    case VALUE_FLOAT_TYPE: return fsv::Value(p->GetNumber());
    case VALUE_BOOL_TYPE: return fsv::Value(p->GetNumber() != 0.0);
    case VALUE_STRING_TYPE: return fsv::Value(p->GetText());
    default: return fsv::Value();
  }
}

static void set_prop(KX_GameObject *o, const std::string &name, const fsv::Value &v)
{
  EXP_Value *old = o->GetProperty(name);
  if (!old) {
    return;
  }
  EXP_Value *nv = nullptr;
  switch (old->GetValueType()) {
    case VALUE_INT_TYPE: nv = new EXP_IntValue((long long)v.as_double()); break;
    case VALUE_FLOAT_TYPE: nv = new EXP_FloatValue(float(v.as_double())); break;
    case VALUE_BOOL_TYPE: nv = new EXP_BoolValue(v.as_bool()); break;
    case VALUE_STRING_TYPE: nv = new EXP_StringValue(v.as_string(), name); break;
    default: return;
  }
  o->SetProperty(name, nv);
  nv->Release();
}

static fsv::Value transform_value(KX_GameObject *o)
{
  const MT_Vector3 pos = o->NodeGetWorldPosition();
  const MT_Matrix3x3 rot = o->NodeGetWorldOrientation();
  fsv::Value v = fsv::Value::object(), p = fsv::Value::array(), r = fsv::Value::array();
  for (int i = 0; i < 3; i++) {
    p.push(double(pos[i]));
    for (int j = 0; j < 3; j++) {
      r.push(double(rot[i][j]));
    }
  }
  v.set("pos", p);
  v.set("rot", r);
  return v;
}

static void move(KX_GameObject *o, const MT_Vector3 &pos, const MT_Matrix3x3 &rot)
{
  o->NodeSetWorldPosition(pos);
  o->NodeSetGlobalOrientation(rot);
  o->NodeUpdateGS(0.0);
  if (o->GetPhysicsController()) {
    o->setLinearVelocity(MT_Vector3(0.0f, 0.0f, 0.0f), false);
  }
}

static void apply_transform(KX_GameObject *o, const fsv::Value &v)
{
  const fsv::Value &p = v.get("pos"), &r = v.get("rot");
  if (p.size() != 3 || r.size() != 9) {
    return;
  }
  MT_Vector3 pos;
  MT_Matrix3x3 rot;
  for (int i = 0; i < 3; i++) {
    pos[i] = p.at(i).as_double();
    for (int j = 0; j < 3; j++) {
      rot[i][j] = r.at(i * 3 + j).as_double();
    }
  }
  move(o, pos, rot);
}

/* ------------------------------------------------------------------ Ligação */

KX_FanaticSceneLink::KX_FanaticSceneLink(frt::Runtime &rt, fanatic::ui::UIManager &ui) : rt_(rt)
{
  /* Todas as cenas do .blend podem ser destino de um trigger ou de um save. */
  Main *bmain = KX_GetActiveEngine()->GetConverter()->GetMain();
  for (Scene *s = (Scene *)bmain->scenes.first; s; s = (Scene *)s->id.next) {
    frt::SceneDesc desc;
    desc.name = s->id.name + 2;
    rt_.scenes.register_scene(desc);
  }

  /* Chamado com a cena antiga ainda viva; a engine troca no fim do quadro. */
  auto prev = rt_.scenes.on_scene_activated;
  rt_.scenes.on_scene_activated = [this, prev](const std::string &name,
                                               const frt::SpawnPoint *sp) {
    if (scene_ && scene_->GetName() != name) {
      if (!need_bind_) {
        capture();
      }
      graphics_.release(); /* a cena antiga ainda existe */
      area_changed_ = KX_GetActiveEngine()->ReplaceScene(scene_->GetName(), name);
    }
    need_bind_ = true;
    if (prev) {
      prev(name, sp);
    }
  };

  /* Saves em "saves_<nome do blend>", ao lado do arquivo do jogo. */
  const std::filesystem::path blend = std::filesystem::u8path(KX_GetMainPath());
  std::filesystem::path dir = blend.parent_path();
  dir /= std::filesystem::u8path("saves_" + blend.stem().u8string());
  game_ = std::make_unique<fsv::GameSystems>(rt_, &ui, dir.u8string());

  game_->collect = [this](fsv::Value &data) {
    capture();
    data.set("world", world_);
    data.set("stats", stats_);
    if (KX_GameObject *p = player()) {
      data.set("player", transform_value(p));
    }
  };
  game_->prepare = [this](const fsv::Value &data) {
    /* Checkpoints de cenas ainda não visitadas precisam existir antes de restaurar. */
    for (const fsv::Value &id : data.get("fanatic").get("checkpoints").get("reached").elements()) {
      fsv::Checkpoint c;
      c.id = id.as_string();
      game_->checkpoints.add(c);
    }
  };
  game_->apply = [this](const fsv::Value &data, std::string *) {
    world_ = data.get("world");
    stats_ = data.get("stats");
    load_player_ = data.get("player");
    spawn_.clear();
    need_bind_ = true;
    loaded_ = true;
    return true;
  };
  game_->fill_meta = [this](fsv::SlotMeta &m) {
    if (m.name.empty()) {
      m.name = m.scene;
    }
  };
  game_->autosave.config.enabled = true;
  game_->autosave.config.on_area_change = false; /* pedido só depois da cena pronta */
  game_->autosave.add_condition("cena pronta", [this]() { return !need_bind_; });
  game_->attach();
  game_->add_menu_buttons();

  graphics_.setup(ui, (dir / "prefs.json").u8string(), bmain);

  /* Layout padrão do menu de pausa, substituível por fanatic_pause.layout. */
  if (fanatic::ui::Screen *menu = ui.screen("Pause")) {
    const std::pair<const char *, float> places[] = {
        {"Resume", -160.0f},
        {"EditHUD", -94.0f},
        {"Save", -28.0f},
        {"Load", 38.0f},
        {"Settings", 104.0f},
        {"Exit", 170.0f}};
    for (const auto &place : places) {
      if (fanatic::ui::Widget *w = menu->root->find(place.first)) {
        w->visible = true;
        w->set_fixed({0.5f, 0.5f}, {0.5f, 0.5f}, {0.0f, place.second}, {320.0f, 52.0f});
      }
    }
  }
  const std::filesystem::path pause_layout_path = blend.parent_path() / "fanatic_pause.layout";
  std::ifstream pause_layout_file(pause_layout_path, std::ios::binary);
  if (pause_layout_file) {
    std::ostringstream contents;
    contents << pause_layout_file.rdbuf();
    std::string error;
    if (!ui.load_screen_text(contents.str(), &error)) {
      std::printf("[Fanatic] layout do menu de pausa invalido (%s): %s\n",
                  pause_layout_path.u8string().c_str(),
                  error.c_str());
    }
  }

  /* Depois de carregar pelo menu de pausa, o jogo volta a rodar. */
  auto emit = ui.emit;
  ui.emit = [this, emit, &ui](const std::string &ev) {
    const bool load = ev.rfind("save:load:", 0) == 0 || ev == "save:continue";
    loaded_ = false;
    if (!graphics_.handle_event(ev) && emit) {
      emit(ev);
    }
    if (load && (loaded_ || game_->loading_pending())) {
      ui.close_menus();
      rt_.resume();
    }
  };
}

KX_GameObject *KX_FanaticSceneLink::find(const std::string &name) const
{
  for (KX_GameObject *o : scene_->GetObjectList()) {
    if (o->GetName() == name) {
      return o;
    }
  }
  return nullptr;
}

KX_GameObject *KX_FanaticSceneLink::player() const
{
  if (!scene_) {
    return nullptr;
  }
  for (KX_GameObject *o : scene_->GetObjectList()) {
    if (o->GetProperty("Player")) {
      return o;
    }
  }
  return scene_->GetActiveCamera();
}

void KX_FanaticSceneLink::begin_frame(KX_Scene *scene)
{
  scene_ = scene;
  actors_.clear();
  const std::string name = scene_->GetName();
  const std::string &current = rt_.scenes.current_scene();
  if (current.empty()) {
    rt_.scenes.load_initial(name);
  }
  else if (current != name && !need_bind_ && !rt_.scenes.busy()) {
    graphics_.forget_scene();      /* a cena antiga já foi destruída */
    rt_.scenes.load_initial(name); /* o próprio jogo trocou de cena */
  }
  if (need_bind_) {
    if (rt_.scenes.current_scene() != name) {
      return; /* esperando a engine trocar a cena */
    }
    bind_scene();
  }
  if (KX_GameObject *p = player()) {
    actors_.push_back({p->GetName(), "player", to_vec(p->NodeGetWorldPosition())});
    for (const std::string &id : triggers_) {
      if (!rt_.triggers.contains(id, actors_.back().position)) {
        armed_[id] = true;
      }
    }
  }
}

void KX_FanaticSceneLink::end_frame(float dt)
{
  if (!need_bind_ && !rt_.scenes.busy()) {
    physics_.update(scene_, dt, rt_.state() == frt::RuntimeState::Running);
  }
  if (!need_bind_) {
    graphics_.update(dt);
  }
  game_->tick(dt);
}

void KX_FanaticSceneLink::bind_scene()
{
  need_bind_ = false;
  for (const std::string &id : triggers_) {
    rt_.triggers.remove(id);
  }
  triggers_.clear();
  armed_.clear();
  rt_.audio.stop_group("sfx");
  rt_.audio.stop_group("ambient");
  rt_.audio.stop_group("voice");

  std::set<std::string> autoplay;
  for (KX_GameObject *o : scene_->GetObjectList()) {
    if (o->GetProperty("SoundFile")) {
      add_sound(o, autoplay);
    }
  }
  for (KX_GameObject *o : scene_->GetObjectList()) {
    if (o->GetProperty("Trigger")) {
      add_trigger(o);
    }
  }
  /* Música continua se a nova cena pede a mesma; as outras param. */
  for (auto it = music_.begin(); it != music_.end();) {
    if (!autoplay.count(it->first)) {
      rt_.audio.stop(it->second);
      it = music_.erase(it);
    }
    else {
      ++it;
    }
  }
  restore();
  graphics_.bind(scene_);
  physics_.build(scene_); /* depois do restore: parte das posições salvas */
  std::printf("[Fanatic] cena pronta: %s (%d triggers)\n",
              scene_->GetName().c_str(),
              int(triggers_.size()));
  if (area_changed_) {
    area_changed_ = false;
    game_->autosave.request("area_change");
  }
}

void KX_FanaticSceneLink::add_sound(KX_GameObject *o, std::set<std::string> &autoplay)
{
  frt::SoundDesc s;
  s.name = text(o, "SoundName");
  if (s.name.empty()) {
    s.name = o->GetName();
  }
  if (!text(o, "Group").empty()) {
    s.group = text(o, "Group");
  }
  s.volume = number(o, "Volume", 1.0f);
  s.loop = flag(o, "Loop");
  s.spatial = flag(o, "Spatial");
  s.max_dist = number(o, "MaxDist", 30.0f);

  char path[FILE_MAX];
  BLI_strncpy(path, text(o, "SoundFile").c_str(), sizeof(path));
  BLI_path_abs(path, KX_GetMainPath().c_str());
  std::error_code ec;
  if (!std::filesystem::exists(std::filesystem::u8path(path), ec)) {
    std::printf("[Fanatic] arquivo de som nao encontrado: %s\n", path);
    return;
  }
  KX_FanaticSoundFile(s.name, path);
  if (!rt_.audio.register_sound(s)) {
    std::printf("[Fanatic] som invalido (Group?): %s\n", s.name.c_str());
    return;
  }
  if (flag(o, "Autoplay")) {
    const frt::Vec3 pos = to_vec(o->NodeGetWorldPosition());
    if (s.group != "music") {
      rt_.audio.play(s.name, &pos);
    }
    else {
      autoplay.insert(s.name);
      const auto it = music_.find(s.name);
      if (it == music_.end() || !rt_.audio.is_playing(it->second)) {
        music_[s.name] = rt_.audio.play(s.name, &pos);
      }
    }
  }
}

void KX_FanaticSceneLink::add_trigger(KX_GameObject *o)
{
  frt::TriggerDesc d;
  d.id = scene_->GetName() + "/" + o->GetName();
  d.filter_tag = "player";
  d.center = to_vec(o->NodeGetWorldPosition());
  /* Caixa alinhada aos eixos (ignora rotação): escala 1 = cubo padrão de 2 m. */
  const MT_Vector3 scale = o->NodeGetWorldScaling();
  d.half_extents = {float(std::fabs(scale.x())),
                    float(std::fabs(scale.y())),
                    float(std::fabs(scale.z()))};
  if (o->GetProperty("Radius")) {
    d.shape = frt::TriggerShape::Sphere;
    d.radius = number(o, "Radius", 1.0f);
  }
  d.once = flag(o, "Once");
  d.cooldown = number(o, "Cooldown", 0.0f);
  d.event_name = text(o, "Event");
  d.sound = text(o, "Sound");
  d.target_scene = text(o, "TargetScene");
  d.use_loading_screen = flag(o, "Loading", true);

  const std::string spawn = text(o, "Spawn");
  const std::string checkpoint = text(o, "Checkpoint");
  if (!d.target_scene.empty()) {
    if (!rt_.scenes.has_scene(d.target_scene)) {
      std::printf("[Fanatic] TargetScene nao existe: %s\n", d.target_scene.c_str());
      d.target_scene.clear();
    }
    else {
      const std::string id = d.id;
      d.condition = [this, id](const frt::TriggerContext &) { return armed_[id]; };
    }
  }
  const std::string scene_name = scene_->GetName();
  const frt::Vec3 center = d.center;
  const bool portal = !d.target_scene.empty();
  d.callback = [this, spawn, checkpoint, scene_name, center, portal](
                   const frt::TriggerContext &c) {
    if (c.event != frt::TriggerEvent::Enter) {
      return;
    }
    if (portal) {
      spawn_ = spawn;
    }
    if (!checkpoint.empty()) {
      fsv::Checkpoint cp;
      cp.id = checkpoint;
      cp.scene = scene_name;
      cp.x = center.x;
      cp.y = center.y;
      cp.z = center.z;
      game_->checkpoints.add(cp);
      const fsv::Checkpoint *now = game_->checkpoints.current();
      if (!now || now->id != checkpoint) {
        game_->checkpoints.activate(checkpoint);
      }
    }
  };
  if (rt_.triggers.add(d)) {
    triggers_.push_back(d.id);
  }
  else {
    std::printf("[Fanatic] trigger ignorado (escala zero ou nome repetido): %s\n", d.id.c_str());
  }
}

/* Guarda os stats do HUD e os objetos marcados com a propriedade "Save". */
void KX_FanaticSceneLink::capture()
{
  if (!scene_) {
    return;
  }
  if (KX_Camera *cam = scene_->GetActiveCamera()) {
    for (const char *name : kStats) {
      if (EXP_Value *p = cam->GetProperty(name)) {
        stats_.set(name, prop_value(p));
      }
    }
  }
  fsv::Value objects = fsv::Value::object();
  for (KX_GameObject *o : scene_->GetObjectList()) {
    if (!o->GetProperty("Save")) {
      continue;
    }
    fsv::Value data = transform_value(o), props = fsv::Value::object();
    for (const std::string &name : o->GetPropertyNames()) {
      props.set(name, prop_value(o->GetProperty(name)));
    }
    data.set("props", props);
    objects.set(o->GetName(), data);
  }
  world_.set(scene_->GetName(), objects);
}

void KX_FanaticSceneLink::restore()
{
  for (const auto &item : world_.get(scene_->GetName()).items()) {
    if (KX_GameObject *o = find(item.first)) {
      apply_transform(o, item.second);
      for (const auto &prop : item.second.get("props").items()) {
        set_prop(o, prop.first, prop.second);
      }
    }
  }
  if (KX_Camera *cam = scene_->GetActiveCamera()) {
    for (const auto &stat : stats_.items()) {
      set_prop(cam, stat.first, stat.second);
    }
  }
  KX_GameObject *p = player();
  if (p && !spawn_.empty()) {
    if (KX_GameObject *target = find(spawn_)) {
      move(p, target->NodeGetWorldPosition(), target->NodeGetWorldOrientation());
    }
    else {
      std::printf("[Fanatic] Spawn nao encontrado: %s\n", spawn_.c_str());
    }
  }
  if (p && load_player_.is_object()) {
    apply_transform(p, load_player_); /* posição do save vence o spawn */
  }
  spawn_.clear();
  load_player_ = fsv::Value();
}
