#include "scene/scene_model.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

#include "core/frame_timer.h"
#include "model/item_effect.h"
#include "model/raster.h"

namespace sacred::scene {

bool SceneModel::actor_perf_ = true;

namespace {

// Größter Abstand des Ursprungs von einer Ecke der Hülle min..max (Knochenraum der Ruhelage): jede Punkt der
// Hülle liegt innerhalb dieser Distanz vom Ursprung.
float corner_radius(const GrnBoneBinding& b) {
    float r = 0;
    for (int kx = 0; kx < 2; ++kx)
        for (int ky = 0; ky < 2; ++ky)
            for (int kz = 0; kz < 2; ++kz) {
                const Vec3 c{kx ? b.max.x : b.min.x, ky ? b.max.y : b.min.y, kz ? b.max.z : b.min.z};
                r = (std::max)(r, float(length(c)));
            }
    return r;
}

// Gleitkommagleichheit der Weltmatrizen: die gleiche Pose ergibt die gleichen Bits (Schritt 3).
bool same_pose(const std::vector<Mat34>& a, const std::vector<Mat34>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        for (int k = 0; k < 12; ++k)
            if (a[i].m[k] != b[i].m[k]) return false;
    return true;
}

}  // namespace

SceneModel::SceneModel(GrnFile model, float scale) : model_(std::move(model)), scale_(scale) {
    if (scale_ != 1.0f)
        for (GrnMesh& m : model_.meshes)
            for (Vec3& p : m.positions) p = p * scale_;
    const std::vector<Mat34> bind = bind_pose_world(model_.skeleton, scale_);
    inverse_bind_.resize(bind.size());
    for (size_t b = 0; b < bind.size(); ++b) inverse_bind_[b] = inverse(bind[b]);
    bind_world_ = world_ = bind;
    for (size_t b = 0; b < model_.skeleton.size() && b < world_.size(); ++b)
        if (model_.skeleton[b].name == "Bip01 Head") head_bone_ = int(b);
    texture_index_.assign(model_.passes.size(), -2);
    // Schritt 1: größter Abstand eines Netzpunkts von dem Knochen, der ihn trägt. Jeder gehäute Punkt der
    // aktuellen Pose liegt innerhalb dieser Distanz vom Knochen der Pose (GrnBoneBinding, in Modelleinheiten).
    for (const GrnMesh& m : model_.meshes) {
        if (!m.bones.empty()) {
            for (const GrnBoneBinding& b : m.bones)
                bone_radius_ = (std::max)(bone_radius_, (std::max)(b.radius, corner_radius(b)) * scale_);
        } else {  // starres Netz: alle Punkte folgen Knochen 0, Abstand vom Ursprung
            for (const Vec3& p : m.positions) bone_radius_ = (std::max)(bone_radius_, float(length(p)));
        }
    }
    // Schritt 1: Ausdehnung der Netze um den Wurzelknochen (Mountpunkt eines gehaltenen Teils): das Culling von
    // Actor mit Zubehör braucht die Ausdehnung des Zubehörs um seinen Aufhängungspunkt.
    if (!bind_world_.empty()) {
        const Vec3 root_o{bind_world_[0].m[3], bind_world_[0].m[7], bind_world_[0].m[11]};
        for (const GrnMesh& m : model_.meshes)
            for (const Vec3& p : m.positions) {
                const Vec3 d{p.x - root_o.x, p.y - root_o.y, p.z - root_o.z};
                bound_radius_ = (std::max)(bound_radius_, float(length(d)));
            }
    }
    // Schritt 2: Puffer der Eckenassembly einmal größer anfordern, nicht je Bild neu.
    size_t max_triangles = 0, max_positions = 0;
    for (const GrnPass& p : model_.passes) max_triangles = (std::max)(max_triangles, p.triangles.size());
    for (const GrnMesh& m : model_.meshes) max_positions = (std::max)(max_positions, m.positions.size());
    max_verts_ = max_triangles * 3 + 1;
    verts_.reserve(max_verts_);
    under_.reserve(max_verts_);
    light_cache_.assign(max_positions + 1, 0xFF);
    pose(0);
}

void SceneModel::set_motion(std::shared_ptr<const GrnFile> motion) {
    if (motion == motion_) return;  // gleiche Bewegung: Bindung bleibt (Modell für viele Kreaturen geteilt)
    motion_ = std::move(motion);
    binding_ = motion_ ? binding_for(motion_) : AnimationBinding{};
}

const std::vector<uint32_t>& SceneModel::pass_positions(size_t pass) {
    pass_positions_.resize(model_.passes.size());
    std::vector<uint32_t>& out = pass_positions_[pass];
    if (!out.empty()) return out;
    const GrnPass& p = model_.passes[pass];
    out.reserve(p.triangles.size() * 3);  // Schritt 2: Puffer einmal anfordern, nicht je push_back
    for (const GrnPassTriangle& pt : p.triangles)
        for (const auto i : model_.meshes[p.mesh].triangles[pt.triangle].position) out.push_back(uint32_t(i));
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

const AnimationBinding& SceneModel::binding_for(const std::shared_ptr<const GrnFile>& motion) {
    for (const auto& b : bindings_)
        if (b.first == motion) return b.second;
    bindings_.emplace_back(motion, bind_animation(model_.skeleton, *motion));
    return bindings_.back().second;
}

namespace {

float looped(float time, float duration) {
    if (duration <= 0) return 0;
    const float t = std::fmod(time, duration);
    return t < 0 ? t + duration : t;
}

}  // namespace

void SceneModel::pose_blend(const std::shared_ptr<const GrnFile>& from, float from_time, float time, float weight) {
    pose_blend_no_skin(from, from_time, time, weight);
    skin_pose();
}

void SceneModel::pose_blend_no_skin(const std::shared_ptr<const GrnFile>& from, float from_time, float time,
                                    float weight) {
    if (!from || !motion_ || weight >= 1) {
        pose_no_skin(time);
        return;
    }
    if (from != from_motion_) {
        from_motion_ = from;
        from_binding_ = binding_for(from);
    }
    blend_world(model_.skeleton,
                PoseSource{&from->animation, &from_binding_, looped(from_time, from->animation.duration)},
                PoseSource{&motion_->animation, &binding_, looped(time, duration())}, weight, scale_, world_);
}

void SceneModel::pose(float time) {
    pose_no_skin(time);
    skin_pose();
}

void SceneModel::pose_no_skin(float time) {
    const float t = looped(time, duration());
    pose_world(model_.skeleton, motion_ ? &motion_->animation : nullptr, motion_ ? &binding_ : nullptr, t, scale_,
               world_);
}

void SceneModel::skin_pose() {
    FramePhase phase(FrameTimer::Phase::Skinning);
    // Schritt 3: die gleiche Pose nicht zweimal skinnen (z. B. Zuschauer, die nicht bewegen).
    if (actor_perf_ && same_pose(world_, skinned_world_)) return;
    skin_meshes(model_, inverse_bind_, world_, skinned_);
    skinned_world_ = world_;
}

void SceneModel::pose_from_world(const std::vector<Mat34>& world) {
    set_world(world);
    skin_pose();
}

void SceneModel::set_world(const std::vector<Mat34>& world) {
    if (world.size() == world_.size()) world_ = world;
}

float SceneModel::lowest_z() const {
    float low = FLT_MAX;
    for (const GrnPass& pass : model_.passes) {
        if (pass.material < 0 || model_.materials[size_t(pass.material)].texture < 0) continue;  // wie draw
        for (const GrnPassTriangle& pt : pass.triangles)
            for (uint32_t p : model_.meshes[pass.mesh].triangles[pt.triangle].position)
                low = (std::min)(low, skinned_[pass.mesh].positions[p].z);
    }
    return low == FLT_MAX ? 0.0f : low;
}

bool SceneModel::entirely_off_screen(const game::View& v, double foot_wx, double foot_wy, double height_units,
                                     double dir_a, double dir_b, double ring_half, float radius) const {
    if (world_.empty()) return false;  // ohne Knochen alles ziehen, nicht cullen
    // Rahmen der Knochen der aktuellen Pose, um radius erweitert: der jede gehäute Punkt und das Zubehör
    // (Schritt 1) liegt innerhalb dieses Rahmens.
    float x0 = FLT_MAX, y0 = FLT_MAX, z0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX, z1 = -FLT_MAX;
    for (const Mat34& w : world_) {
        const Vec3 o{w.m[3], w.m[7], w.m[11]};
        x0 = (std::min)(x0, o.x - radius);
        y0 = (std::min)(y0, o.y - radius);
        z0 = (std::min)(z0, o.z - radius);
        x1 = (std::max)(x1, o.x + radius);
        y1 = (std::max)(y1, o.y + radius);
        z1 = (std::max)(z1, o.z + radius);
    }
    // Modellraum -> Bildschirmraum wie draw: x = ox + s * (a * x + b * y), y = oy - s * (-vs * (b * x - a * y) +
    // vc * (z + h)). Der Rahmen des Boxes enthält ihre Ecken, also alle Punkte des Actors.
    const float s = float(game::kModelPixels * v.zoom);
    const float ox = float(v.screen_x(foot_wx)), oy = float(v.screen_y(foot_wy));
    const float a = float(dir_a), b = float(dir_b), h = float(height_units);
    const float vs = float(game::kViewSin), vc = float(game::kViewCos);
    float sx0 = FLT_MAX, sy0 = FLT_MAX, sx1 = -FLT_MAX, sy1 = -FLT_MAX;
    for (int kx = 0; kx < 2; ++kx)
        for (int ky = 0; ky < 2; ++ky)
            for (int kz = 0; kz < 2; ++kz) {
                const float px = kx ? x1 : x0, py = ky ? y1 : y0, pz = kz ? z1 : z0;
                const float x = ox + s * (a * px + b * py);
                const float y = oy - s * (-vs * (b * px - a * py) + vc * (pz + h));
                sx0 = (std::min)(sx0, x);
                sx1 = (std::max)(sx1, x);
                sy0 = (std::min)(sy0, y);
                sy1 = (std::max)(sy1, y);
            }
    if (sx1 >= 0 && sy1 >= 0 && sx0 <= float(v.width) && sy0 <= float(v.height)) return false;
    // Der Lebensring liegt am Fußpunkt (health_ring.h): ganz außerhalb nur, wenn auch er außerhalb ist.
    const double margin = ring_half * s + 1.0;
    const double sx = v.screen_x(foot_wx), sy = v.screen_y(foot_wy);
    return sx < -margin || sy < -margin || sx > v.width + margin || sy > v.height + margin;
}

SceneModel::ScreenEntry* SceneModel::screen_find(const game::View& v, double foot_wx, double foot_wy,
                                                 double height_units, double dir_a, double dir_b) {
    for (ScreenEntry& e : screen_)
        if (e.valid && e.fx == foot_wx && e.fy == foot_wy && e.height == height_units && e.a == dir_a && e.b == dir_b &&
            e.cam_x == v.cam_x && e.cam_y == v.cam_y && e.zoom == v.zoom && e.width == v.width &&
            e.screen_h == v.height && e.ambient == ambient_share && e.texture_override == texture_override &&
            e.texture_fallback == texture_fallback && e.world_depth == world_depth && same_pose(e.world, world_))
            return &e;
    return nullptr;
}

void SceneModel::screen_key(ScreenEntry& e, const game::View& v, double foot_wx, double foot_wy, double height_units,
                            double dir_a, double dir_b) {
    e.valid = true;
    e.world = world_;
    e.fx = foot_wx;
    e.fy = foot_wy;
    e.height = height_units;
    e.a = dir_a;
    e.b = dir_b;
    e.cam_x = v.cam_x;
    e.cam_y = v.cam_y;
    e.zoom = v.zoom;
    e.width = v.width;
    e.screen_h = v.height;
    e.ambient = ambient_share;
    e.texture_override = texture_override;
    e.texture_fallback = texture_fallback;
    e.world_depth = world_depth;
    e.passes.assign(model_.passes.size(), PassCache{});
    for (PassCache& p : e.passes) p.verts.reserve(max_verts_);
    e.shadow.clear();
    e.shadow_valid = false;
}

const TexRef* SceneModel::shimmer_texture(int index, TextureLookup& lookup, TexturePages& pages) {
    if (index < 0) return nullptr;
    const uint32_t key = 0x80000000u | uint32_t(index);  // apart from the keys of the effect layers
    shimmer_ref_ = TexRef();
    shimmer_ref_.id = pages.animated(key);
    const Image* piece = lookup.get_by_index(uint32_t(index));
    if (!piece) return nullptr;
    shimmer_ref_.width = piece->width;
    shimmer_ref_.height = piece->height;
    if (!shimmer_ref_.id) {
        const Image own = *piece;  // the next lookup may move it
        const Image* shade = lookup.get("GRN_SHADETEXTURE04");
        if (!shade) return nullptr;
        Image light;
        compose_shimmer(own, *shade, light);
        shimmer_ref_.id = pages.animated(key, light);
    }
    return shimmer_ref_.id ? &shimmer_ref_ : nullptr;
}

void SceneModel::draw_effect_layer(Renderer& r, const TexRef& main) {
    size_t front = 0;
    under_.clear();
    for (size_t i = 0; i + 2 < verts_.size(); i += 3) {
        const Vertex &a = verts_[i], &b = verts_[i + 1], &c = verts_[i + 2];
        if ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x) >= 0) continue;  // Rückseite
        for (size_t k = 0; k < 3; ++k) {
            const Vertex v = verts_[i + k];
            verts_[front++] = v;
            Vertex u = v;
            u.u = (v.u - main.u0) / main.su;  // Lage im Seitenatlas zurückrechnen
            u.v = (v.v - main.v0) / main.sv;
            u.color = 0xFFFFFFFFu;
            under_.push_back(u);
        }
    }
    verts_.resize(front);
    r.set_alpha_test(false, 0x40);
    if (!under_.empty())
        r.draw_triangles(effect_layer, under_.data(), int(under_.size()), BlendMode::Alpha, DepthMode::Test);
}

void SceneModel::draw_glow(Renderer& r, const TexRef& main) {
    under_ = verts_;
    for (Vertex& v : under_) {
        v.u = (v.u - main.u0) / main.su * 3.0f;
        v.v = (v.v - main.v0) / main.sv * 3.0f;
        v.color = glow_color_;
    }
    r.set_wrap(true);
    r.set_alpha_test(false, 0x40);
    r.draw_triangles(glow_layer_, under_.data(), int(under_.size()), BlendMode::Additive, DepthMode::Test);
}

namespace {
// Schatten liegen hinter allen Modellen (deren z um 0,5 liegt) und vor dem gelöschten Z-Puffer.
constexpr float kShadowZ = 0.999f;
}  // namespace

void SceneModel::draw_shadow(Renderer& r, const game::View& v, double foot_wx, double foot_wy, double height_units,
                             double dir_a, double dir_b) {
    FramePhase phase(FrameTimer::Phase::Shadows);
    if (!r.rasterizes()) return;
    // Schritt 5: der Schatten kommt aus den bereits gehäuten Punkten (skinned_), nicht aus einem zweiten
    // Skinning; seine Ecken werden wie die des Modells wiederholt (Schritt 3).
    ScreenEntry* entry = nullptr;
    if (actor_perf_) {
        entry = screen_find(v, foot_wx, foot_wy, height_units, dir_a, dir_b);
        if (!entry) {
            entry = &screen_[screen_next_++ % kScreenEntries];
            screen_key(*entry, v, foot_wx, foot_wy, height_units, dir_a, dir_b);
        }
    }
    if (entry && entry->shadow_valid) {
        r.set_alpha_test(false, 0x40);
        if (!entry->shadow.empty())
            r.draw_triangles(0, entry->shadow.data(), int(entry->shadow.size()), BlendMode::Alpha, DepthMode::Once);
        return;
    }
    const float s = float(game::kModelPixels * v.zoom);
    const float ox = float(v.screen_x(foot_wx)), oy = float(v.screen_y(foot_wy));
    const float a = float(dir_a), b = float(dir_b), h = float(height_units);
    const float vs = float(game::kViewSin), vc = float(game::kViewCos);
    verts_.clear();
    for (const GrnPass& pass : model_.passes) {
        if (pass.material < 0 || model_.materials[size_t(pass.material)].texture < 0) continue;  // wie draw
        const std::vector<Vec3>& pos = skinned_[pass.mesh].positions;
        for (const GrnPassTriangle& pt : pass.triangles) {
            for (uint32_t index : model_.meshes[pass.mesh].triangles[pt.triangle].position) {
                const Vec3 p = pos[index];
                const float x = a * p.x + b * p.y + 0.5f * p.z, y = b * p.x - a * p.y - 0.5f * p.z;
                Vertex vx;
                vx.x = ox + s * x;
                vx.y = oy - s * (-vs * y + vc * h);
                vx.z = kShadowZ;
                vx.color = 0xAA000000u;  // Textur +0x9C (WEATHER_RAIN01): schwarz, Alpha 170 in allen Texeln
                verts_.push_back(vx);
            }
        }
    }
    r.set_alpha_test(false, 0x40);
    if (!verts_.empty()) r.draw_triangles(0, verts_.data(), int(verts_.size()), BlendMode::Alpha, DepthMode::Once);
    if (entry) {
        entry->shadow = verts_;
        entry->shadow_valid = true;
    }
}

void SceneModel::draw_shadow_dots(Renderer& r, const game::View& v, double foot_wx, double foot_wy, double height_units,
                                  double dir_a, double dir_b, float size, TextureLookup& lookup,
                                  TexturePages& pages) const {
    if (!r.rasterizes()) return;
    uint32_t index = 0;
    if (!lookup.locate_index("SHADOWDOT", &index)) return;
    const TexRef* tr = pages.get(index, false);
    if (!tr) return;
    const float s = float(game::kModelPixels * v.zoom);
    const float ox = float(v.screen_x(foot_wx)), oy = float(v.screen_y(foot_wy));
    const float a = float(dir_a), b = float(dir_b), h = float(height_units);
    const float vs = float(game::kViewSin), vc = float(game::kViewCos);
    // Lage eines Knochens auf dem Boden (x rechts, y zum Betrachter); fehlt er, gilt (fx, fy).
    auto bone = [&](const char* name, float fx, float fy, float& x, float& y) {
        x = fx;
        y = fy;
        for (size_t i = 0; i < model_.skeleton.size() && i < world_.size(); ++i) {
            if (model_.skeleton[i].name != name) continue;
            const Vec3 p = world_[i].transform_point(Vec3{});
            x = a * p.x + b * p.y;
            y = b * p.x - a * p.y;
            return;
        }
    };
    float rx = 0, ry = 0, lx = 0, ly = 0, mx = 0, my = 0;
    bone("__Root", 0, 0, rx, ry);
    bone("Bip01 R Foot", rx, ry, mx, my);
    bone("Bip01 L Foot", rx, ry, lx, ly);
    // Halbe Seite 0,6 x Größe an der Wurzel, zwei Drittel davon halbwegs zu den Füßen, zwei Drittel davon an ihnen.
    const float h0 = 0.6f * size, h1 = h0 * 2.0f / 3.0f, h2 = h1 * 2.0f / 3.0f;
    const float dots[5][3] = {{rx, ry, h0},
                              {(rx + mx) * 0.5f, (ry + my) * 0.5f, h1},
                              {(rx + lx) * 0.5f, (ry + ly) * 0.5f, h1},
                              {mx, my, h2},
                              {lx, ly, h2}};
    std::vector<Vertex> quads;
    quads.reserve(20);  // Schritt 2: fünf Quadrate je Aufruf, Puffer einmal anfordern
    for (const auto& d : dots) {
        Vertex q[4];
        for (int c = 0; c < 4; ++c) {
            const float cx = (c & 1) ? 1.0f : -1.0f, cy = (c & 2) ? 1.0f : -1.0f;
            const float x = d[0] + cx * d[2], y = d[1] + cy * d[2];
            q[c] = Vertex{ox + s * x,
                          oy - s * (-vs * y + vc * h),
                          kShadowZ,
                          tr->map_u(cx * 0.5f + 0.5f),
                          tr->map_v(cy * 0.5f + 0.5f),
                          0x50000000u};
        }
        for (int c : {0, 1, 2, 1, 2, 3}) quads.push_back(q[c]);
    }
    r.set_filter(TextureFilter::Linear);
    r.set_alpha_test(false, 0x40);
    r.draw_triangles(tr->id, quads.data(), int(quads.size()), BlendMode::Alpha, DepthMode::Test);
}

void SceneModel::draw(Renderer& r, const game::View& v, double foot_wx, double foot_wy, double height_units,
                      double dir_a, double dir_b, TextureLookup& lookup, TexturePages& pages) {
    const float s = float(game::kModelPixels * v.zoom);
    const float ox = float(v.screen_x(foot_wx)), oy = float(v.screen_y(foot_wy));
    const float a = float(dir_a), b = float(dir_b), h = float(height_units);
    const float vs = float(game::kViewSin), vc = float(game::kViewCos);
    // Zum Licht hin im Rahmen der Modelle (x rechts, y zum Betrachter, z oben), siehe scene_model.h.
    const Vec3 to_light = normalize(Vec3{-1.0f, 1.0f, 3.0f});
    const float ambient = 0.7f * ambient_share;
    // Ausrichtung ohne Spiegelung (die Modelle sind rechtshändig: x vorn, z oben): lokales x zeigt in die
    // Laufrichtung (a, b) (rechts, zum Betrachter), lokales y = oben x vorn = (b, -a).
    auto rotate = [&](Vec3 p) { return Vec3{a * p.x + b * p.y, b * p.x - a * p.y, p.z}; };
    last_x0 = last_y0 = FLT_MAX;
    last_x1 = last_y1 = -FLT_MAX;
    last_triangles = 0;
    last_has_head = head_bone_ >= 0;
    if (last_has_head) {
        const Mat34& head = world_[size_t(head_bone_)];
        const Vec3 p = rotate(Vec3{head.m[3], head.m[7], head.m[11]});
        last_head_x = ox + s * p.x;
        last_head_y = oy - s * (-vs * p.y + vc * (p.z + h));
    }
    // Tiefe des Fußpunkts zum Betrachter (Bodenebene, relativ zur Bildmitte), nur mit world_depth.
    const float foot_toward =
        world_depth ? float(vc * (foot_wy - v.cam_y) / (game::kModelPixels * game::kViewSin)) : 0.0f;
    const float depth_scale = world_depth ? 8000.0f : 4000.0f;
    // Without pixels (headless run) only the hit frame is needed: no shading, no layers.
    const bool pixels = r.rasterizes();
    // Schritt 3: die Ecken desselben Bildes wiederholen (gleiche Pose, Lage, Kamera und Zeichenzustand); die
    // schimmernden und leuchtenden Durchgänge mit ihren Layern nicht cachen (animierte Texturen).
    ScreenEntry* entry = nullptr;
    if (pixels && actor_perf_ && !shimmer_ && !glow_layer_ && !effect_layer) {
        entry = screen_find(v, foot_wx, foot_wy, height_units, dir_a, dir_b);
        if (!entry) {
            entry = &screen_[screen_next_++ % kScreenEntries];
            screen_key(*entry, v, foot_wx, foot_wy, height_units, dir_a, dir_b);
        }
    }
    r.set_filter(TextureFilter::Linear);
    r.set_alpha_test(!shimmer_, 0x40);
    for (size_t pi = 0; pi < model_.passes.size(); ++pi) {
        const GrnPass& pass = model_.passes[pi];
        const GrnMaterial* mat = pass.material >= 0 ? &model_.materials[size_t(pass.material)] : nullptr;
        if (!mat || mat->texture < 0) continue;  // reine Farbdurchgänge sind Hilfsgeometrie (docs/module-model.md)
        int& ti = texture_index_[pi];
        if (ti == -2) {
            uint32_t index = 0;
            ti = lookup.locate_index(model_.textures[size_t(mat->texture)].name, &index) ? int(index) : -1;
        }
        const int use = texture_override >= 0 ? texture_override : ti >= 0 ? ti : texture_fallback;
        const TexRef* tr = shimmer_   ? shimmer_texture(use, lookup, pages)
                           : use >= 0 ? pages.get(uint32_t(use), false)
                                      : nullptr;
        if (shimmer_ && !tr) continue;
        // Modelltexturen wiederholen sich (UVs außerhalb 0..1). Nicht auf einer Seitentextur und nicht bei Größen,
        // die keine Zweierpotenz sind (BOTTLE.TGA 160 x 128): ältere Karten füllen die auf, dann liefe es ins Leere.
        r.set_wrap(tr && tr->su == 1.0f && tr->sv == 1.0f && (tr->width & (tr->width - 1)) == 0 &&
                   (tr->height & (tr->height - 1)) == 0);
        const GrnMesh& mesh = model_.meshes[pass.mesh];
        const std::vector<Vec3>& pos = skinned_[pass.mesh].positions;
        const std::vector<Mat34>& mats = skinned_[pass.mesh].matrices;
        const std::vector<Vec3>* uvs = nullptr;
        if (!pass.uv.constant && pass.uv.set < mesh.tex_coord_sets.size()) uvs = &mesh.tex_coord_sets[pass.uv.set];
        verts_.clear();
        PassCache* cached = nullptr;
        if (entry && size_t(pi) < entry->passes.size() && entry->passes[pi].valid) cached = &entry->passes[pi];
        if (cached) {
            // Schritt 3: die Ecken dieses Durchgangs vom letzten Bild wiederholen.
            last_x0 = (std::min)(last_x0, cached->x0);
            last_x1 = (std::max)(last_x1, cached->x1);
            last_y0 = (std::min)(last_y0, cached->y0);
            last_y1 = (std::max)(last_y1, cached->y1);
            last_triangles += cached->triangles;
            if (!cached->verts.empty())
                r.draw_triangles(tr ? tr->id : 0, cached->verts.data(), int(cached->verts.size()),
                                 shimmer_ ? BlendMode::Additive : BlendMode::Alpha, DepthMode::TestWrite);
            continue;
        }
        if (!pixels) {
            for (const uint32_t i : pass_positions(pi)) {
                const Vec3 p = rotate(pos[i]);
                const float x = ox + s * p.x;
                const float y = oy - s * (-vs * p.y + vc * (p.z + h));
                last_x0 = (std::min)(last_x0, x);
                last_x1 = (std::max)(last_x1, x);
                last_y0 = (std::min)(last_y0, y);
                last_y1 = (std::max)(last_y1, y);
            }
            last_triangles += uint32_t(pass.triangles.size());
            continue;
        }
        // Schritt 4: Licht je Ecke einmal pro (Position, Normal)-Paar, nicht je Dreieck; 0xFF: noch nicht.
        std::vector<uint8_t>& light = light_cache_;
        std::fill(light.begin(), light.begin() + mesh.positions.size(), 0xFF);
        float px0 = FLT_MAX, py0 = FLT_MAX, px1 = -FLT_MAX, py1 = -FLT_MAX;  // Rahmen dieses Durchgangs
        for (const GrnPassTriangle& pt : pass.triangles) {
            const GrnTriangle& tri = mesh.triangles[pt.triangle];
            Vec3 wp[3];
            for (int c = 0; c < 3; ++c) wp[c] = rotate(pos[tri.position[c]]);
            Vec3 n[3];
            bool face_normal[3] = {};
            for (int c = 0; c < 3; ++c) {
                n[c] = tri.normal[c] < mesh.normals.size()
                           ? normalize(rotate(mats[tri.position[c]].transform_vector(mesh.normals[tri.normal[c]])))
                           : Vec3{};
                face_normal[c] = length(n[c]) < 0.5f;  // fehlende Eckennormale: Flächendreiecksnormale
            }
            // Die Flächendreiecksnormale nur, wenn sie gebraucht wird (Schritt 4: nicht je Dreieck vorrechnen).
            Vec3 face;
            if (face_normal[0] || face_normal[1] || face_normal[2])
                face = normalize(cross(wp[1] - wp[0], wp[2] - wp[0]));
            for (int c = 0; c < 3; ++c) {
                const Vec3& nn = face_normal[c] ? face : n[c];
                const Vec3 p = wp[c];
                const float pz = p.z + h;
                const float up = -vs * p.y + vc * pz, toward = vc * p.y + vs * pz;
                Vertex vx;
                vx.x = ox + s * p.x;
                vx.y = oy - s * up;
                px0 = (std::min)(px0, vx.x);
                px1 = (std::max)(px1, vx.x);
                py0 = (std::min)(py0, vx.y);
                py1 = (std::max)(py1, vx.y);
                last_x0 = (std::min)(last_x0, vx.x);
                last_x1 = (std::max)(last_x1, vx.x);
                last_y0 = (std::min)(last_y0, vx.y);
                last_y1 = (std::max)(last_y1, vx.y);
                vx.z = (std::min)(1.0f, (std::max)(0.0f, 0.5f - (toward + foot_toward) / depth_scale));
                float u = 0, vv = 0;
                if (uvs && pt.uv_index[c] < uvs->size()) {
                    u = (*uvs)[pt.uv_index[c]].x;
                    vv = (*uvs)[pt.uv_index[c]].y;
                }
                vx.u = tr ? tr->map_u(u) : 0;
                vx.v = tr ? tr->map_v(vv) : 0;
                const uint32_t ip = tri.position[c];
                uint32_t l;
                if (tri.normal[c] == ip && light[ip] != 0xFF) {
                    l = light[ip];  // Schritt 4: schon berechnet für diese (Position, Normal)
                } else {
                    const float lf = (std::min)(1.0f, ambient + (std::max)(0.0f, dot(nn, to_light)));
                    l = round_u8(lf * 255.0f);
                    if (tri.normal[c] == ip) light[ip] = uint8_t(l);
                }
                vx.color = shimmer_ ? shimmer_ : 0xFF000000u | l << 16 | l << 8 | l;
                verts_.push_back(vx);
            }
            ++last_triangles;
        }
        if (entry) {  // Schritt 3: für das nächste Bild merken
            PassCache& pc = entry->passes[pi];
            pc.valid = true;
            pc.verts = verts_;
            pc.x0 = px0 == FLT_MAX ? 0.0f : px0;
            pc.y0 = py0 == FLT_MAX ? 0.0f : py0;
            pc.x1 = px1 == -FLT_MAX ? 0.0f : px1;
            pc.y1 = py1 == -FLT_MAX ? 0.0f : py1;
            pc.triangles = uint32_t(pass.triangles.size());
        }
        const bool layered = effect_layer && tr && !verts_.empty();
        if (layered) draw_effect_layer(r, *tr);
        if (!verts_.empty())
            r.draw_triangles(tr ? tr->id : 0, verts_.data(), int(verts_.size()),
                             shimmer_ ? BlendMode::Additive : BlendMode::Alpha, DepthMode::TestWrite);
        if (layered) r.set_alpha_test(true, 0x40);
        if (glow_layer_ && tr && !verts_.empty()) {
            draw_glow(r, *tr);
            r.set_alpha_test(!shimmer_, 0x40);
        }
    }
    r.set_wrap(false);
    r.set_alpha_test(false, 0x40);
}

}  // namespace sacred::scene
