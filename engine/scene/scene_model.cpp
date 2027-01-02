#include "scene/scene_model.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

#include "core/frame_timer.h"
#include "model/item_effect.h"

namespace sacred::scene {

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
    pose(0);
}

void SceneModel::set_motion(std::shared_ptr<const GrnFile> motion) {
    if (motion == motion_) return;  // gleiche Bewegung: Bindung bleibt (Modell für viele Kreaturen geteilt)
    motion_ = std::move(motion);
    binding_ = motion_ ? binding_for(motion_) : AnimationBinding{};
}

const SceneModel::PassCache& SceneModel::pass_cache(size_t pass) {
    pass_cache_.resize(model_.passes.size());
    PassCache& c = pass_cache_[pass];
    if (!c.triangles.empty()) return c;
    const GrnPass& p = model_.passes[pass];
    const GrnMesh& mesh = model_.meshes[p.mesh];
    const std::vector<Vec3>* uvs = nullptr;
    if (!p.uv.constant && p.uv.set < mesh.tex_coord_sets.size()) uvs = &mesh.tex_coord_sets[p.uv.set];
    std::vector<uint64_t> keys;
    c.triangles.resize(p.triangles.size());
    for (size_t t = 0; t < p.triangles.size(); ++t) {
        const GrnPassTriangle& pt = p.triangles[t];
        const GrnTriangle& tri = mesh.triangles[pt.triangle];
        for (int k = 0; k < 3; ++k) {
            const uint32_t pos = tri.position[k], normal = tri.normal[k];
            auto it = std::lower_bound(c.positions.begin(), c.positions.end(), pos);
            if (it == c.positions.end() || *it != pos) it = c.positions.insert(it, pos);
            c.triangles[t].pos[k] = uint32_t(it - c.positions.begin());

            const uint64_t key = (uint64_t(pos) << 32) | normal;
            auto kn = std::lower_bound(keys.begin(), keys.end(), key);
            if (kn == keys.end() || *kn != key) {
                kn = keys.insert(kn, key);
                c.normals.push_back(PassCache::NormalKey{pos, normal});
            }
            c.triangles[t].normal[k] = uint32_t(kn - keys.begin());
            c.triangles[t].u[k] = uvs && pt.uv_index[k] < uvs->size() ? (*uvs)[size_t(pt.uv_index[k])].x : 0;
            c.triangles[t].v[k] = uvs && pt.uv_index[k] < uvs->size() ? (*uvs)[size_t(pt.uv_index[k])].y : 0;
        }
    }
    c.corners = p.triangles.size() * 3;
    return c;
}

const std::vector<std::vector<uint32_t>>& SceneModel::used_positions() {
    if (!used_positions_.empty()) return used_positions_;
    used_positions_.resize(model_.meshes.size());
    for (size_t pi = 0; pi < model_.passes.size(); ++pi) {
        const PassCache& c = pass_cache(pi);
        std::vector<uint32_t>& out = used_positions_[model_.passes[pi].mesh];
        out.insert(out.end(), c.positions.begin(), c.positions.end());
    }
    for (auto& v : used_positions_) {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
    }
    return used_positions_;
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

namespace {

uint32_t light_byte(float light) {
    return uint32_t(std::lround((std::min)(1.0f, light) * 255.0f));
}

}  // namespace

void SceneModel::prepare_pose(float a, float b, float ambient) {
    if (pose_ready_ && pose_a_ == a && pose_b_ == b && pose_ambient_ == ambient && pose_motion_ == motion_.get() &&
        pose_from_ == from_motion_.get() && pose_blended_ == (skinned_blended_ && from_motion_ != nullptr) &&
        pose_t_ == skinned_t_ && pose_from_time_ == skinned_from_time_ && pose_weight_ == skinned_weight_)
        return;
    FramePhase phase(FrameTimer::Phase::Skinning);
    pose_ready_ = true;
    screen_ready_ = false;
    pose_a_ = a;
    pose_b_ = b;
    pose_ambient_ = ambient;
    pose_motion_ = motion_.get();
    pose_from_ = from_motion_.get();
    pose_blended_ = skinned_blended_ && from_motion_ != nullptr;
    pose_t_ = skinned_t_;
    pose_from_time_ = skinned_from_time_;
    pose_weight_ = skinned_weight_;
    to_light_ = normalize(Vec3{-1.0f, 1.0f, 3.0f});

    const auto rotate = [a, b](Vec3 p) { return Vec3{a * p.x + b * p.y, b * p.x - a * p.y, p.z}; };
    size_t pos_total = 0, norm_total = 0, tri_total = 0;
    for (size_t pi = 0; pi < model_.passes.size(); ++pi) {
        const PassCache& c = pass_cache(pi);
        pass_cache_[pi].pos_begin = pos_total;
        pass_cache_[pi].norm_begin = norm_total;
        pass_cache_[pi].tri_begin = tri_total;
        pos_total += c.positions.size();
        norm_total += c.normals.size();
        tri_total += c.triangles.size();
    }
    pos_rot_.resize(pos_total);
    norm_rot_.resize(norm_total);
    norm_light_.resize(norm_total);
    face_light_.assign(tri_total, 0);
    for (size_t pi = 0; pi < model_.passes.size(); ++pi) {
        const PassCache& c = pass_cache(pi);
        const GrnMesh& mesh = model_.meshes[model_.passes[pi].mesh];
        const std::vector<Vec3>& pos = skinned_[model_.passes[pi].mesh].positions;
        const std::vector<Mat34>& mats = skinned_[model_.passes[pi].mesh].matrices;
        for (size_t i = 0; i < c.positions.size(); ++i) pos_rot_[c.pos_begin + i] = rotate(pos[c.positions[i]]);
        for (size_t i = 0; i < c.normals.size(); ++i) {
            const PassCache::NormalKey& key = c.normals[i];
            Vec3 n = key.normal < mesh.normals.size()
                         ? normalize(rotate(mats[key.position].transform_vector(mesh.normals[key.normal])))
                         : Vec3{};
            if (length(n) < 0.5f) n = Vec3{};
            norm_rot_[c.norm_begin + i] = n;
            const uint32_t l =
                light_byte(n.x == 0 && n.y == 0 && n.z == 0 ? 0 : ambient + (std::max)(0.0f, dot(n, to_light_)));
            norm_light_[c.norm_begin + i] = 0xFF000000u | l << 16 | l << 8 | l;
        }
        // Eine ausgeartete Normale nimmt die Flächennormale des Dreiecks (wie zuvor je Ecke).
        for (size_t ti = 0; ti < c.triangles.size(); ++ti) {
            const PassCache::Triangle& t = c.triangles[ti];
            Vec3 face{};
            for (int k = 0; k < 3; ++k) {
                const Vec3& n = norm_rot_[c.norm_begin + t.normal[k]];
                if (n.x != 0 || n.y != 0 || n.z != 0) continue;
                if (face.x == 0 && face.y == 0 && face.z == 0)
                    face = normalize(cross(pos_rot_[c.pos_begin + t.pos[1]] - pos_rot_[c.pos_begin + t.pos[0]],
                                           pos_rot_[c.pos_begin + t.pos[2]] - pos_rot_[c.pos_begin + t.pos[0]]));
                const uint32_t l = light_byte(ambient + (std::max)(0.0f, dot(face, to_light_)));
                face_light_[c.tri_begin + ti] = 0xFF000000u | l << 16 | l << 8 | l;
                break;
            }
        }
    }
}

void SceneModel::ensure_screen(float s, float ox, float oy, float h, float vs, float vc, float foot_toward,
                               float depth_scale) {
    const float key[8] = {s, ox, oy, h, vs, vc, foot_toward, depth_scale};
    if (screen_ready_ && std::equal(key, key + 8, screen_key_)) return;
    screen_ready_ = true;
    std::copy(key, key + 8, screen_key_);
    screen_pos_.resize(pos_rot_.size());
    shadow_pos_.resize(pos_rot_.size());
    const float a = pose_a_, b = pose_b_;
    for (size_t i = 0; i < pos_rot_.size(); ++i) {
        const Vec3& p = pos_rot_[i];
        const float rot_y = p.y, pz = p.z + h;
        const float up = -vs * rot_y + vc * pz, toward = vc * rot_y + vs * pz;
        screen_pos_[i] = {ox + s * p.x, oy - s * up,
                          (std::min)(1.0f, (std::max)(0.0f, 0.5f - (toward + foot_toward) / depth_scale)), toward};
        const float x = a * p.x + b * p.y + 0.5f * p.z, y = b * p.x - a * p.y - 0.5f * p.z;
        shadow_pos_[i] = {ox + s * x, oy - s * (-vs * y + vc * h)};
    }
}

void SceneModel::pose_blend(const std::shared_ptr<const GrnFile>& from, float from_time, float time, float weight) {
    FramePhase phase(FrameTimer::Phase::Skinning);
    if (!from || !motion_ || weight >= 1) {
        pose(time);
        return;
    }
    const float t = looped(time, duration());
    const float ft = looped(from_time, from->animation.duration);
    if (skinned_ready_ && skinned_blended_ && skinned_motion_ == motion_.get() && skinned_from_ == from.get() &&
        skinned_t_ == t && skinned_from_time_ == ft && skinned_weight_ == weight)
        return;
    if (from != from_motion_) {
        from_motion_ = from;
        from_binding_ = binding_for(from);
    }
    blend_world(model_.skeleton, PoseSource{&from->animation, &from_binding_, ft},
                PoseSource{&motion_->animation, &binding_, t}, weight, scale_, world_);
    skin_meshes(model_, inverse_bind_, world_, skinned_, &used_positions());
    skinned_ready_ = true;
    skinned_blended_ = true;
    skinned_motion_ = motion_.get();
    skinned_from_ = from.get();
    skinned_t_ = t;
    skinned_from_time_ = ft;
    skinned_weight_ = weight;
    pose_ready_ = false;
}

void SceneModel::pose(float time) {
    FramePhase phase(FrameTimer::Phase::Skinning);
    const float t = looped(time, duration());
    if (skinned_ready_ && !skinned_blended_ && skinned_motion_ == motion_.get() && skinned_t_ == t) return;
    pose_world(model_.skeleton, motion_ ? &motion_->animation : nullptr, motion_ ? &binding_ : nullptr, t, scale_,
               world_);
    skin_meshes(model_, inverse_bind_, world_, skinned_, &used_positions());
    skinned_ready_ = true;
    skinned_blended_ = false;
    skinned_motion_ = motion_.get();
    skinned_from_ = nullptr;
    skinned_t_ = t;
    skinned_weight_ = 1;
    pose_ready_ = false;
}

void SceneModel::pose_from_world(const std::vector<Mat34>& world) {
    FramePhase phase(FrameTimer::Phase::Skinning);
    if (world.size() == world_.size()) world_ = world;
    skin_meshes(model_, inverse_bind_, world_, skinned_, &used_positions());
    skinned_ready_ = false;
    pose_ready_ = false;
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
    const float s = float(game::kModelPixels * v.zoom);
    const float ox = float(v.screen_x(foot_wx)), oy = float(v.screen_y(foot_wy));
    const float a = float(dir_a), b = float(dir_b), h = float(height_units);
    const float vs = float(game::kViewSin), vc = float(game::kViewCos);
    prepare_pose(a, b, 0.7f * ambient_share);
    ensure_screen(s, ox, oy, h, vs, vc, 0, 1);
    const float W = float(r.width()), H = float(r.height());
    size_t max_corners = 0;
    for (size_t pi = 0; pi < model_.passes.size(); ++pi)
        if (model_.passes[pi].material >= 0 && model_.materials[size_t(model_.passes[pi].material)].texture >= 0)
            max_corners += pass_cache(pi).corners;
    // Puffer über die ganze Lebensdauer des Modells: keine Nullung und keine Neuanlage je Bild.
    shadow_verts_.resize(max_corners);
    size_t at = 0;
    for (size_t pi = 0; pi < model_.passes.size(); ++pi) {
        const GrnPass& pass = model_.passes[pi];
        if (pass.material < 0 || model_.materials[size_t(pass.material)].texture < 0) continue;  // wie draw
        const PassCache& c = pass_cache(pi);
        for (const PassCache::Triangle& t : c.triangles) {
            const FlatPos& p0 = shadow_pos_[c.pos_begin + t.pos[0]];
            const FlatPos& p1 = shadow_pos_[c.pos_begin + t.pos[1]];
            const FlatPos& p2 = shadow_pos_[c.pos_begin + t.pos[2]];
            if ((p0.x < 0 && p1.x < 0 && p2.x < 0) || (p0.x > W && p1.x > W && p2.x > W) ||
                (p0.y < 0 && p1.y < 0 && p2.y < 0) || (p0.y > H && p1.y > H && p2.y > H))
                continue;
            shadow_verts_[at++] = Vertex{p0.x, p0.y, kShadowZ, 0, 0, 0xAA000000u};
            shadow_verts_[at++] = Vertex{p1.x, p1.y, kShadowZ, 0, 0, 0xAA000000u};
            shadow_verts_[at++] = Vertex{p2.x, p2.y, kShadowZ, 0, 0, 0xAA000000u};
        }
    }
    r.set_alpha_test(false, 0x40);
    if (at) r.draw_triangles(0, shadow_verts_.data(), int(at), BlendMode::Alpha, DepthMode::Once);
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
    prepare_pose(a, b, 0.7f * ambient_share);
    // Tiefe des Fußpunkts zum Betrachter (Bodenebene, relativ zur Bildmitte), nur mit world_depth.
    const float foot_toward =
        world_depth ? float(vc * (foot_wy - v.cam_y) / (game::kModelPixels * game::kViewSin)) : 0.0f;
    const float depth_scale = world_depth ? 8000.0f : 4000.0f;
    // Without pixels (headless run) only the hit frame is needed: no shading, no layers.
    const bool pixels = r.rasterizes();
    if (pixels) ensure_screen(s, ox, oy, h, vs, vc, foot_toward, depth_scale);
    const float W = float(r.width()), H = float(r.height());
    r.set_filter(TextureFilter::Linear);
    r.set_alpha_test(!shimmer_, 0x40);
    last_x0 = last_y0 = FLT_MAX;
    last_x1 = last_y1 = -FLT_MAX;
    last_triangles = 0;
    last_has_head = head_bone_ >= 0;
    if (last_has_head) {
        const Mat34& head = world_[size_t(head_bone_)];
        const Vec3 p = {a * head.m[3] + b * head.m[7], b * head.m[3] - a * head.m[7], head.m[11]};
        last_head_x = ox + s * p.x;
        last_head_y = oy - s * (-vs * p.y + vc * (p.z + h));
    }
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
        const PassCache& c = pass_cache(pi);
        if (!pixels) {
            for (uint32_t i : c.positions) {
                const Vec3 p = pos_rot_[c.pos_begin + i];
                const float x = ox + s * p.x;
                const float y = oy - s * (-vs * p.y + vc * (p.z + h));
                last_x0 = (std::min)(last_x0, x);
                last_x1 = (std::max)(last_x1, x);
                last_y0 = (std::min)(last_y0, y);
                last_y1 = (std::max)(last_y1, y);
            }
            last_triangles += uint32_t(c.triangles.size());
            continue;
        }
        for (uint32_t i : c.positions) {
            const ScreenPos& p = screen_pos_[c.pos_begin + i];
            last_x0 = (std::min)(last_x0, p.x);
            last_x1 = (std::max)(last_x1, p.x);
            last_y0 = (std::min)(last_y0, p.y);
            last_y1 = (std::max)(last_y1, p.y);
        }
        verts_.resize(c.corners);
        size_t at = 0;
        for (size_t tri = 0; tri < c.triangles.size(); ++tri) {
            const PassCache::Triangle& t = c.triangles[tri];
            const ScreenPos& p0 = screen_pos_[c.pos_begin + t.pos[0]];
            const ScreenPos& p1 = screen_pos_[c.pos_begin + t.pos[1]];
            const ScreenPos& p2 = screen_pos_[c.pos_begin + t.pos[2]];
            if ((p0.x < 0 && p1.x < 0 && p2.x < 0) || (p0.x > W && p1.x > W && p2.x > W) ||
                (p0.y < 0 && p1.y < 0 && p2.y < 0) || (p0.y > H && p1.y > H && p2.y > H))
                continue;
            const ScreenPos* p[3] = {&p0, &p1, &p2};
            const uint32_t face = face_light_[c.tri_begin + tri];
            for (int k = 0; k < 3; ++k) {
                const Vec3& n = norm_rot_[c.norm_begin + t.normal[k]];
                const uint32_t col =
                    face && n.x == 0 && n.y == 0 && n.z == 0 ? face : norm_light_[c.norm_begin + t.normal[k]];
                verts_[at++] = Vertex{p[k]->x,
                                      p[k]->y,
                                      p[k]->z,
                                      tr ? tr->map_u(t.u[k]) : 0,
                                      tr ? tr->map_v(t.v[k]) : 0,
                                      shimmer_ ? shimmer_ : col};
            }
        }
        verts_.resize(at);
        last_triangles += uint32_t(c.triangles.size());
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
