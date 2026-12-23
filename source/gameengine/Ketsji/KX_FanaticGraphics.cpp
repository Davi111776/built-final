/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "KX_FanaticGraphics.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <vector>

#include "BKE_main.h"
#include "BLI_listbase.h"
#include "DNA_ID.h"
#include "DNA_image_types.h"
#include "DNA_light_types.h"
#include "DNA_scene_types.h"
#include "GPU_texture.h"

#include "EXP_FloatValue.h"
#include "FR_Lighting.h"
#include "FS_Game.h"
#include "KX_Camera.h"
#include "KX_Light.h"
#include "KX_Scene.h"
#include "RAS_2DFilter.h"
#include "RAS_2DFilterData.h"
#include "RAS_2DFilterManager.h"

namespace fr = fanatic::renderer;
namespace fsv = fanatic::save;
namespace fui = fanatic::ui;

/* Números altos para não colidir com os filtros do jogo. */
static const unsigned int kOutlinePass = 9000;
static const unsigned int kSunPass = 9001;

static const char *kOutlineShader = R"(
uniform sampler2D bgl_RenderedTexture;
uniform sampler2D bgl_DepthTexture;
uniform vec2 bgl_TextureCoordinateOffset[9];
uniform float fn_outline;
in vec4 bgl_TexCoord;
out vec4 fragColor;

void main()
{
  vec2 uv = bgl_TexCoord.xy;
  vec4 color = texture(bgl_RenderedTexture, uv);
  float center = texture(bgl_DepthTexture, uv).r;
  float edge = 0.0;
  for (int i = 1; i < 9; i += 2) {
    edge += texture(bgl_DepthTexture, uv + bgl_TextureCoordinateOffset[i]).r - center;
  }
  edge = smoothstep(0.05, 0.2, abs(edge) / max(1.0 - center, 0.00001));
  fragColor = vec4(color.rgb * (1.0 - edge * clamp(fn_outline, 0.0, 1.0)), color.a);
}
)";

/* God rays (borrão radial do céu) e reflexos da lente, na mesma passada. */
static const char *kSunShader = R"(
uniform sampler2D bgl_RenderedTexture;
uniform sampler2D bgl_DepthTexture;
uniform float fn_sunx;
uniform float fn_suny;
uniform float fn_rays;
uniform float fn_flare;
in vec4 bgl_TexCoord;
out vec4 fragColor;

float sky(vec2 uv)
{
  return step(0.99999, texture(bgl_DepthTexture, uv).r);
}

void main()
{
  vec2 uv = bgl_TexCoord.xy;
  vec2 sun = vec2(fn_sunx, fn_suny);
  vec4 color = texture(bgl_RenderedTexture, uv);
  vec3 add = vec3(0.0);
  if (fn_rays > 0.0) {
    vec2 delta = (sun - uv) / 32.0;
    vec2 p = uv;
    float weight = 1.0;
    for (int i = 0; i < 32; i++) {
      p += delta;
      add += texture(bgl_RenderedTexture, p).rgb * sky(p) * weight;
      weight *= 0.93;
    }
    add *= fn_rays / 16.0 * max(0.0, 1.0 - distance(uv, sun));
  }
  if (fn_flare > 0.0 && all(greaterThan(sun, vec2(0.0))) && all(lessThan(sun, vec2(1.0)))) {
    float visible = sky(sun);
    for (int i = 1; i <= 3; i++) {
      vec2 ghost = mix(sun, vec2(1.0) - sun, float(i) * 0.3);
      float ring = smoothstep(0.03 * float(i), 0.0, distance(uv, ghost));
      add += vec3(0.5, 0.35, 0.8 - 0.2 * float(i)) * ring * fn_flare * visible * 0.4;
    }
  }
  fragColor = vec4(color.rgb + add, color.a);
}
)";

/* ------------------------------------------------------------------- Menu */

static void button(fui::Widget *root, const char *name, const char *event, float y)
{
  fui::Widget *b = root->add(fui::WidgetType::Button, name);
  b->click_event = event;
  b->font_size = 22;
  b->set_fixed({0.5f, 0.5f}, {0.5f, 0.5f}, {0.0f, y}, {360.0f, 52.0f});
}

void KX_FanaticGraphics::setup(fui::UIManager &ui, const std::string &prefs_file, Main *bmain)
{
  ui_ = &ui;
  prefs_file_ = prefs_file;
  bmain_ = bmain;
  fsv::PrefsStore prefs;
  prefs.load(prefs_file_);
  profile_ = Profile(std::clamp(int(prefs.get("profile").as_int(High)), 0, 2));
  show_fps_ = prefs.get("fps").as_bool(false);

  if (fui::Screen *s = ui.create_screen("Settings", 25, true, true)) {
    fui::Widget *root = s->root.get();
    fui::Widget *bg = root->add(fui::WidgetType::Panel, "Background");
    bg->set_stretch(0, 0, 0, 0);
    bg->bg = {0.04f, 0.04f, 0.07f, 0.95f};
    button(root, "Low", "gfx:low", -130.0f);
    button(root, "Medium", "gfx:medium", -64.0f);
    button(root, "High", "gfx:high", 2.0f);
    button(root, "Fps", "gfx:fps", 90.0f);
    button(root, "Back", "back", 170.0f);
  }
  if (fui::Screen *hud = ui.screen("HUD")) {
    fui::Widget *text = hud->root->find("FpsText");
    if (!text) {
      text = hud->root->add(fui::WidgetType::Text, "FpsText");
      text->font_size = 18;
      text->set_fixed({0.0f, 0.0f}, {0.0f, 0.0f}, {20.0f, 20.0f}, {260.0f, 30.0f});
    }
  }
  refresh_menu();
}

void KX_FanaticGraphics::refresh_menu()
{
  fui::Screen *s = ui_ ? ui_->screen("Settings") : nullptr;
  if (!s) {
    return;
  }
  const char *names[] = {"Low", "Medium", "High"};
  const char *labels[] = {"Qualidade baixa", "Qualidade média", "Qualidade ultra"};
  for (int i = 0; i < 3; i++) {
    if (fui::Widget *b = s->root->find(names[i])) {
      b->text = i == profile_ ? std::string("> ") + labels[i] + " <" : labels[i];
    }
  }
  if (fui::Widget *b = s->root->find("Fps")) {
    b->text = show_fps_ ? "FPS: ligado" : "FPS: desligado";
  }
  if (fui::Widget *b = s->root->find("Back")) {
    b->text = "Voltar";
  }
}

void KX_FanaticGraphics::save_prefs() const
{
  fsv::PrefsStore prefs;
  prefs.set("profile", fsv::Value(int(profile_)));
  prefs.set("fps", fsv::Value(show_fps_));
  if (!prefs.save(prefs_file_).ok()) {
    std::printf("[Fanatic] nao foi possivel salvar as configuracoes\n");
  }
}

bool KX_FanaticGraphics::handle_event(const std::string &ev)
{
  if (ev == "gfx:fps") {
    show_fps_ = !show_fps_;
  }
  else if (ev == "gfx:low" || ev == "gfx:medium" || ev == "gfx:high") {
    profile_ = ev == "gfx:low" ? Low : ev == "gfx:medium" ? Medium : High;
    apply_profile();
  }
  else {
    return false;
  }
  refresh_menu();
  save_prefs();
  return true;
}

/* -------------------------------------------------------------- Qualidade */

void KX_FanaticGraphics::bind(KX_Scene *scene)
{
  release();
  scene_ = scene;
  data_ = scene->GetBlenderScene();
  original_ = {data_->eevee.flag,
               data_->eevee.taa_samples,
               data_->gm.samples_per_frame,
               data_->eevee.shadow_cube_size,
               data_->eevee.shadow_cascade_size,
               data_->eevee.volumetric_tile_size,
               data_->eevee.volumetric_samples};
  light_timer_ = 0.0f;
  apply_profile();
}

/* Ultra = exatamente o que o .blend pede; os outros perfis só reduzem. */
void KX_FanaticGraphics::apply_profile()
{
  if (!data_) {
    apply_texture_profile();
    return;
  }
  SceneEEVEE &e = data_->eevee;
  e.flag = original_.flag;
  e.taa_samples = original_.taa;
  data_->gm.samples_per_frame = original_.samples_per_frame;
  e.shadow_cube_size = original_.cube;
  e.shadow_cascade_size = original_.cascade;
  e.volumetric_tile_size = original_.vol_tile;
  e.volumetric_samples = original_.vol_samples;

  if (profile_ == Low) {
    e.flag &= ~(SCE_EEVEE_SSR_ENABLED | SCE_EEVEE_GTAO_ENABLED | SCE_EEVEE_BLOOM_ENABLED |
                SCE_EEVEE_SHADOW_SOFT | SCE_EEVEE_VOLUMETRIC_SHADOWS);
    data_->gm.samples_per_frame = 1;
    e.shadow_cube_size = std::min(original_.cube, 256);
    e.shadow_cascade_size = std::min(original_.cascade, 512);
    e.volumetric_tile_size = std::max(original_.vol_tile, 16);
    e.volumetric_samples = std::min(original_.vol_samples, 32);
  }
  else if (profile_ == Medium) {
    e.flag |= SCE_EEVEE_SSR_HALF_RESOLUTION;
    e.flag &= ~SCE_EEVEE_VOLUMETRIC_SHADOWS;
    data_->gm.samples_per_frame = std::min(original_.samples_per_frame, 2);
    e.shadow_cube_size = std::min(original_.cube, 512);
    e.shadow_cascade_size = std::min(original_.cascade, 1024);
    e.volumetric_tile_size = std::max(original_.vol_tile, 8);
    e.volumetric_samples = std::min(original_.vol_samples, 48);
  }
  scene_->AppendToIdsToUpdateInAllRenderPasses(&data_->id, ID_RECALC_COPY_ON_WRITE);
  light_timer_ = 0.0f; /* reavalia as luzes já */
  apply_texture_profile();
}

void KX_FanaticGraphics::restore_texture_profile()
{
  if (!bmain_) {
    for (const TextureOverride &override : texture_overrides_) {
      GPU_texture_free(override.original);
    }
    texture_overrides_.clear();
    return;
  }
  std::set<Image *> current_images;
  LISTBASE_FOREACH (Image *, image, &bmain_->images) {
    current_images.insert(image);
  }
  for (const TextureOverride &override : texture_overrides_) {
    if (current_images.count(override.image)) {
      GPUTexture *&slot = override.image->gputexture[TEXTARGET_2D][override.eye];
      if (slot == override.view) {
        slot = override.original;
        GPU_texture_free(override.view);
        continue;
      }
    }
    GPU_texture_free(override.original);
  }
  texture_overrides_.clear();
}

void KX_FanaticGraphics::apply_texture_profile()
{
  if (!bmain_) {
    return;
  }
  const int mip_start = profile_ == Low ? 2 : profile_ == Medium ? 1 : 0;
  if (mip_start == 0) {
    restore_texture_profile();
    return;
  }

  std::set<Image *> current_images;
  LISTBASE_FOREACH (Image *, image, &bmain_->images) {
    current_images.insert(image);
    for (int eye = 0; eye < 2; eye++) {
      GPUTexture *&slot = image->gputexture[TEXTARGET_2D][eye];
      auto existing = std::find_if(texture_overrides_.begin(),
                                   texture_overrides_.end(),
                                   [image, eye](const TextureOverride &item) {
                                     return item.image == image && item.eye == eye;
                                   });
      if (existing != texture_overrides_.end()) {
        if (slot != existing->view) {
          GPU_texture_free(existing->original);
          texture_overrides_.erase(existing);
        }
        else {
          const int mip_count = GPU_texture_mip_count(existing->original);
          if (mip_count <= 1) {
            slot = existing->original;
            GPU_texture_free(existing->view);
            texture_overrides_.erase(existing);
            continue;
          }
          const int texture_mip_start = std::min(mip_start, mip_count - 1);
          if (existing->mip_start == texture_mip_start) {
            continue;
          }
          if (!(GPU_texture_usage(existing->original) & GPU_TEXTURE_USAGE_MIP_SWIZZLE_VIEW)) {
            if (logged_texture_view_failures_.insert(image).second) {
              std::printf("[Fanatic] textura nao suporta limite de resolucao: %s\n", image->id.name + 2);
            }
            continue;
          }
          GPUTexture *view = GPU_texture_create_view("fanatic quality texture",
                                                      existing->original,
                                                      GPU_texture_format(existing->original),
                                                      texture_mip_start,
                                                      mip_count - texture_mip_start,
                                                      0,
                                                      1,
                                                      false);
          if (view) {
            slot = view;
            GPU_texture_free(existing->view);
            existing->view = view;
            existing->mip_start = texture_mip_start;
          }
          else if (logged_texture_view_failures_.insert(image).second) {
            std::printf("[Fanatic] nao foi possivel limitar a resolucao da textura: %s\n",
                        image->id.name + 2);
          }
          continue;
        }
      }
      if (!slot) {
        continue;
      }
      const int mip_count = GPU_texture_mip_count(slot);
      if (mip_count <= 1) {
        continue;
      }
      GPUTexture *original = slot;
      const int texture_mip_start = std::min(mip_start, mip_count - 1);
      if (!(GPU_texture_usage(original) & GPU_TEXTURE_USAGE_MIP_SWIZZLE_VIEW)) {
        if (logged_texture_view_failures_.insert(image).second) {
          std::printf("[Fanatic] textura nao suporta limite de resolucao: %s\n", image->id.name + 2);
        }
        continue;
      }
      GPUTexture *view = GPU_texture_create_view("fanatic quality texture",
                                                  original,
                                                  GPU_texture_format(original),
                                                  texture_mip_start,
                                                  mip_count - texture_mip_start,
                                                  0,
                                                  1,
                                                  false);
      if (view) {
        slot = view;
        texture_overrides_.push_back({image, eye, texture_mip_start, original, view});
      }
      else if (logged_texture_view_failures_.insert(image).second) {
        std::printf("[Fanatic] nao foi possivel limitar a resolucao da textura: %s\n",
                    image->id.name + 2);
      }
    }
  }

  for (auto it = texture_overrides_.begin(); it != texture_overrides_.end();) {
    if (!current_images.count(it->image)) {
      logged_texture_view_failures_.erase(it->image);
      GPU_texture_free(it->original);
      it = texture_overrides_.erase(it);
    }
    else {
      ++it;
    }
  }
}

void KX_FanaticGraphics::release()
{
  if (!scene_) {
    forget_scene();
    return;
  }
  const Profile chosen = profile_;
  profile_ = High;
  apply_profile();
  profile_ = chosen;
  restore_texture_profile();
  restore_lights();
  RAS_2DFilterManager *filters = scene_->Get2DFilterManager();
  for (unsigned int pass : {kOutlinePass, kSunPass}) {
    if (RAS_2DFilter *f = filters->GetFilterPass(pass)) {
      f->SetEnabled(false);
    }
  }
  scene_ = nullptr;
  data_ = nullptr;
}

void KX_FanaticGraphics::forget_scene()
{
  restore_texture_profile();
  if (data_) { /* só dados do Blender: a cena do jogo não existe mais */
    data_->eevee.flag = original_.flag;
    data_->eevee.taa_samples = original_.taa;
    data_->gm.samples_per_frame = original_.samples_per_frame;
    data_->eevee.shadow_cube_size = original_.cube;
    data_->eevee.shadow_cascade_size = original_.cascade;
    data_->eevee.volumetric_tile_size = original_.vol_tile;
    data_->eevee.volumetric_samples = original_.vol_samples;
  }
  for (const auto &item : light_modes_) {
    item.first->mode = item.second;
  }
  light_modes_.clear();
  hidden_.clear();
  scene_ = nullptr;
  data_ = nullptr;
}

/* ------------------------------------------------------------------ Luzes */

void KX_FanaticGraphics::restore_lights()
{
  /* Só religa objetos que ainda existem. */
  for (KX_LightObject *light : scene_->GetLightList()) {
    if (hidden_.count(light)) {
      light->SetVisible(true, false);
    }
  }
  hidden_.clear();
  for (const auto &item : light_modes_) {
    item.first->mode = item.second;
    scene_->AppendToIdsToUpdateInAllRenderPasses(&item.first->id, ID_RECALC_COPY_ON_WRITE);
  }
  light_modes_.clear();
}

/* Baixa: 4 luzes e 1 sombra. Média: 8 e 2. Alta: sem limite. */
void KX_FanaticGraphics::update_lights()
{
  if (profile_ == High) {
    if (!hidden_.empty() || !light_modes_.empty()) {
      restore_lights();
    }
    return;
  }
  KX_Camera *cam = scene_->GetActiveCamera();
  if (!cam) {
    return;
  }
  auto vec = [](const MT_Vector3 &v) {
    return fr::Vec3{float(v.x()), float(v.y()), float(v.z())};
  };

  std::vector<KX_LightObject *> objects;
  std::vector<fr::Light> lights;
  for (KX_LightObject *object : scene_->GetLightList()) {
    /* Luz escondida pelo próprio jogo fica fora da disputa. */
    if (!object->GetVisible() && !hidden_.count(object)) {
      continue;
    }
    Light *la = object->GetLight();
    fr::Light l;
    l.id = uint32_t(objects.size());
    l.type = la->type == LA_SUN  ? fr::LightType::Directional :
             la->type == LA_SPOT ? fr::LightType::Spot :
                                   fr::LightType::Point;
    l.position = vec(object->NodeGetWorldPosition());
    l.intensity = la->energy;
    l.range = std::max(la->att_dist, 1.0f);
    l.priority = int(object->GetPropertyNumber("LightPriority", 0.0f));
    const auto saved = light_modes_.find(la);
    l.cast_shadows = ((saved != light_modes_.end() ? saved->second : la->mode) & LA_SHADOW) != 0;
    objects.push_back(object);
    lights.push_back(l);
  }

  fr::QualitySettings quality = fr::make_settings(profile_ == Low ? fr::QualityProfile::Low :
                                                                    fr::QualityProfile::Medium);
  fr::set_effect(quality, fr::Effect::DynamicShadows, true);
  const fr::LightSelection chosen = fr::select_lights(
      lights, vec(cam->NodeGetWorldPosition()), quality);
  const std::set<uint32_t> on(chosen.dynamic.begin(), chosen.dynamic.end());
  const std::set<uint32_t> shadow(chosen.shadow_casters.begin(), chosen.shadow_casters.end());

  std::set<Light *> with_shadow;
  for (uint32_t i : shadow) {
    with_shadow.insert(objects[i]->GetLight());
  }
  for (uint32_t i = 0; i < objects.size(); i++) {
    KX_LightObject *object = objects[i];
    if (!on.count(i) && !hidden_.count(object)) {
      object->SetVisible(false, false);
      hidden_.insert(object);
    }
    else if (on.count(i) && hidden_.count(object)) {
      object->SetVisible(true, false);
      hidden_.erase(object);
    }
    Light *la = object->GetLight();
    const int original = light_modes_.count(la) ? light_modes_[la] : la->mode;
    const int mode = with_shadow.count(la) ? original : (original & ~LA_SHADOW);
    if (mode != la->mode) {
      light_modes_.emplace(la, original);
      la->mode = mode;
      scene_->AppendToIdsToUpdateInAllRenderPasses(&la->id, ID_RECALC_COPY_ON_WRITE);
    }
  }
}

/* ---------------------------------------------------------------- Filtros */

static void set_uniform_prop(KX_Camera *cam, const char *name, float value)
{
  EXP_FloatValue *v = new EXP_FloatValue(value);
  cam->SetProperty(name, v);
  v->Release();
}

static void enable_filter(RAS_2DFilterManager *filters,
                          unsigned int pass,
                          bool on,
                          const char *shader,
                          KX_Camera *cam,
                          const std::vector<std::string> &uniforms)
{
  RAS_2DFilter *f = filters->GetFilterPass(pass);
  if (!f && on) {
    RAS_2DFilterData data;
    data.filterPassIndex = pass;
    data.filterMode = RAS_2DFilterManager::FILTER_CUSTOMFILTER;
    data.shaderText = shader;
    data.gameObject = cam;
    data.propertyNames = uniforms;
    data.mipmap = false;
    f = filters->AddFilter(data);
  }
  if (f) {
    f->SetEnabled(on);
  }
}

/* Só liga com a propriedade na câmera: Outline, GodRays, Flare. */
void KX_FanaticGraphics::update_filters()
{
  KX_Camera *cam = scene_->GetActiveCamera();
  if (!cam) {
    return;
  }
  RAS_2DFilterManager *filters = scene_->Get2DFilterManager();
  const bool allowed = profile_ != Low;
  const float outline = allowed ? cam->GetPropertyNumber("Outline", 0.0f) : 0.0f;
  float rays = allowed ? cam->GetPropertyNumber("GodRays", 0.0f) : 0.0f;
  float flare = profile_ == High ? cam->GetPropertyNumber("Flare", 0.0f) : 0.0f;

  float sun_x = 0.0f, sun_y = 0.0f;
  bool sun_ahead = false;
  if (rays > 0.0f || flare > 0.0f) {
    for (KX_LightObject *light : scene_->GetLightList()) {
      if (light->GetLight()->type != LA_SUN) {
        continue;
      }
      /* O sol brilha em -Z; a direção até ele é +Z. w = 0: ponto no infinito. */
      const MT_Vector3 dir = light->NodeGetWorldOrientation() * MT_Vector3(0.0f, 0.0f, 1.0f);
      const MT_Vector4 clip = cam->GetProjectionMatrix() *
                              (cam->GetModelviewMatrix() *
                               MT_Vector4(dir.x(), dir.y(), dir.z(), 0.0f));
      if (clip.w() > 0.0001f) {
        sun_x = float(clip.x() / clip.w()) * 0.5f + 0.5f;
        sun_y = float(clip.y() / clip.w()) * 0.5f + 0.5f;
        sun_ahead = true;
      }
      break;
    }
  }
  if (!sun_ahead) {
    rays = flare = 0.0f;
  }

  /* Os uniforms dos filtros vêm de propriedades da câmera. */
  if (outline > 0.0f) {
    set_uniform_prop(cam, "fn_outline", outline);
  }
  if (sun_ahead) {
    set_uniform_prop(cam, "fn_sunx", sun_x);
    set_uniform_prop(cam, "fn_suny", sun_y);
    set_uniform_prop(cam, "fn_rays", rays);
    set_uniform_prop(cam, "fn_flare", flare);
  }
  enable_filter(filters, kOutlinePass, outline > 0.0f, kOutlineShader, cam, {"fn_outline"});
  enable_filter(filters,
                kSunPass,
                sun_ahead && (rays > 0.0f || flare > 0.0f),
                kSunShader,
                cam,
                {"fn_sunx", "fn_suny", "fn_rays", "fn_flare"});
}

/* ----------------------------------------------------------------- Quadro */

void KX_FanaticGraphics::update(float dt)
{
  const auto now = std::chrono::steady_clock::now();
  if (last_.time_since_epoch().count() != 0) {
    frames_.add(std::chrono::duration<double, std::milli>(now - last_).count());
  }
  last_ = now;

  text_timer_ -= dt;
  if (text_timer_ <= 0.0f && ui_) {
    text_timer_ = 0.5f;
    if (fui::Screen *hud = ui_->screen("HUD")) {
      if (fui::Widget *w = hud->root->find("FpsText")) {
        char text[64] = "";
        const fr::FrameTimeSummary s = frames_.summary();
        if (show_fps_ && s.samples) {
          std::snprintf(text, sizeof(text), "%.0f FPS  %.1f ms", s.fps_avg, s.avg_ms);
        }
        w->text = text;
      }
    }
  }

  if (!scene_) {
    return;
  }
  light_timer_ -= dt;
  if (light_timer_ <= 0.0f) {
    light_timer_ = 0.25f;
    update_lights();
  }
  texture_timer_ -= dt;
  if (texture_timer_ <= 0.0f) {
    texture_timer_ = 1.0f;
    apply_texture_profile();
  }
  update_filters();
}
