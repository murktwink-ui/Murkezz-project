// Optionaler Bildphasen-Timer und Äquivalenz der zwischengespeicherten Modellposen: das Cache-Verhalten darf
// weder die gezeichneten Pixel noch den Trefferrahmen verändern.
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "assets/texture.h"
#include "check.h"
#include "core/file.h"
#include "core/frame_timer.h"
#include "game/game.h"
#include "gfx/soft_renderer.h"
#include "model/render.h"
#include "scene/scene_model.h"
#include "scene/texture_pages.h"

using namespace sacred;
using sacred::test::check;

namespace {

GrnFile sample_model() {
    GrnFile g;
    for (int b = 0; b < 4; ++b) {
        GrnBone bone;
        bone.name = "b" + std::to_string(b);
        bone.parent = b == 0 ? 0 : uint32_t(b - 1);
        bone.rotation = Quat{0, 0, 0, 1};
        g.skeleton.push_back(bone);
    }
    GrnMesh mesh;
    GrnBoneBinding bind0, bind1;
    bind0.bone = 1;
    bind1.bone = 2;
    mesh.bones = {bind0, bind1};
    for (int p = 0; p < 8; ++p) {
        mesh.positions.push_back(Vec3{float(p % 4) * 10.0f, float(p / 4) * 10.0f, float(p) * 2.0f});
        mesh.normals.push_back(normalize(Vec3{float(p % 3) - 1.0f, float(p / 4) - 0.5f, 1.0f}));
        mesh.tex_coord_sets.emplace_back();
        mesh.tex_coord_sets[0].push_back(Vec3{float(p % 4) * 0.25f, float(p / 4) * 0.5f, 0});
        mesh.weight_start.push_back(uint32_t(mesh.weights.size()));
        mesh.weights.push_back(GrnWeight{0, 0.6f});
        mesh.weights.push_back(GrnWeight{1, 0.4f});
    }
    mesh.weight_start.push_back(uint32_t(mesh.weights.size()));
    for (uint32_t t = 0; t < 6; ++t) {
        GrnTriangle tri;
        tri.position[0] = t % 8;
        tri.position[1] = (t + 1) % 8;
        tri.position[2] = (t + 2) % 8;
        for (int k = 0; k < 3; ++k) tri.normal[k] = tri.position[k];
        mesh.triangles.push_back(tri);
    }
    g.meshes.push_back(std::move(mesh));
    GrnTexture tex;
    tex.name = "SAMPLE.TGA";
    tex.width = 64;
    tex.height = 64;
    g.textures.push_back(tex);
    GrnMaterial mat;
    mat.texture = 0;
    g.materials.push_back(mat);
    GrnPass pass;
    pass.mesh = 0;
    pass.material = 0;
    pass.uv.constant = false;
    pass.uv.set = 0;
    for (uint32_t t = 0; t < g.meshes[0].triangles.size(); ++t) {
        GrnPassTriangle pt;
        pt.triangle = t;
        for (int k = 0; k < 3; ++k) pt.uv_index[k] = g.meshes[0].triangles[t].position[k];
        pass.triangles.push_back(pt);
    }
    g.passes.push_back(std::move(pass));
    return g;
}

std::shared_ptr<const GrnFile> sample_motion(const GrnFile& model) {
    auto g = std::make_shared<GrnFile>();
    g->skeleton = model.skeleton;
    for (size_t b = 1; b < model.skeleton.size(); ++b) {
        GrnTrack tr;
        tr.bone = int(b);
        tr.name = model.skeleton[b].name;
        tr.rotation.times = {0.0f, 1.0f};
        tr.rotation.stride = 4;
        tr.rotation.mode = 1;
        tr.rotation.values = {0, 0, 0, 1, 0.2f, 0.1f, 0.05f, 0.97f};
        g->animation.tracks.push_back(tr);
    }
    g->animation.duration = 1.0f;
    return g;
}

Image draw_sample(scene::SceneModel& m, Renderer& r, TextureLookup& lookup, scene::TexturePages& pages,
                  const game::View& v, float time, bool bypass_cache, bool blended) {
    auto motion = sample_motion(m.model());
    m.set_motion(motion);
    if (bypass_cache) {
        if (blended) {
            m.pose_blend(motion, time - 0.2f, time + 0.3f, 0.5f);
            m.pose_blend(motion, time - 0.2f, time, 0.5f);
        } else {
            m.pose(time + 0.3f);
            m.pose(time);
        }
    } else if (blended) {
        m.pose_blend(motion, time - 0.2f, time, 0.5f);
    } else {
        m.pose(time);
    }
    m.draw_shadow(r, v, 10.0, 20.0, 40.0, 1.0, 0.0);
    m.draw(r, v, 10.0, 20.0, 40.0, 1.0, 0.0, lookup, pages);
    Image out;
    r.end_frame(&out);
    return out;
}

}  // namespace

SACRED_TEST(frame_timer_switch) {
    check(!FrameTimer::enabled(), "Bildphasen-Messung ist aus");
    FrameTimer::enable(true);
    check(FrameTimer::enabled(), "Bildphasen-Messung lässt sich einschalten");
    {
        FramePhase phase(FrameTimer::Phase::Ground);
    }
    {
        FramePhase phase(FrameTimer::Phase::Skinning);
    }
    FrameTimer::frame();
    FrameTimer::enable(false);
    check(!FrameTimer::enabled(), "Bildphasen-Messung lässt sich ausschalten");
    FrameTimer::frame();
}

SACRED_TEST(scene_model_pose_cache_pixels) {
    const std::string tex_path = temp_directory() + "/sacred_frame_timer_empty.tex";
    std::vector<uint8_t> empty(0x100, 0);
    empty[0] = 'T';
    empty[1] = 'E';
    empty[2] = 'X';
    write_file(tex_path, empty);
    TextureArchive archive(tex_path);
    game::View v;
    v.width = 320;
    v.height = 240;
    v.zoom = 1.0;
    v.cam_x = 0;
    v.cam_y = 0;

    const GrnFile model = sample_model();
    TextureLookup lookup;
    TextureLookup lookup2;
    SoftRenderer r1(320, 240), r2(320, 240);
    scene::TexturePages pages1(r1, archive), pages2(r2, archive);
    scene::SceneModel m1(model, 1.0f), m2(model, 1.0f);
    m1.world_depth = true;
    m2.world_depth = true;
    m1.ambient_share = scene::SceneModel::kShareFigure;
    m2.ambient_share = scene::SceneModel::kShareFigure;
    r1.begin_frame(0xff101820u);
    r2.begin_frame(0xff101820u);
    const Image a = draw_sample(m1, r1, lookup, pages1, v, 0.25f, false, false);
    const Image b = draw_sample(m2, r2, lookup2, pages2, v, 0.25f, true, false);
    check(a.width == b.width && a.height == b.height && a.pixels == b.pixels,
          "Zwischengespeicherte Pose zeichnet pixelgleich zur frisch berechneten Pose");
    check(m1.last_x0 == m2.last_x0 && m1.last_y0 == m2.last_y0 && m1.last_x1 == m2.last_x1 &&
              m1.last_y1 == m2.last_y1 && m1.last_triangles == m2.last_triangles,
          "Trefferrahmen und Dreieckszahl bleiben gleich");
    bool same_world = m1.world().size() == m2.world().size();
    for (size_t i = 0; same_world && i < m1.world().size(); ++i)
        for (int e = 0; e < 12 && same_world; ++e) same_world = m1.world()[i].m[e] == m2.world()[i].m[e];
    check(same_world, "Knochenmatrizen bleiben gleich");
    re::remove_file(tex_path);
}

SACRED_TEST(scene_model_blend_cache_pixels) {
    const std::string tex_path = temp_directory() + "/sacred_frame_timer_empty.tex";
    std::vector<uint8_t> empty(0x100, 0);
    empty[0] = 'T';
    empty[1] = 'E';
    empty[2] = 'X';
    write_file(tex_path, empty);
    TextureArchive archive(tex_path);
    game::View v;
    v.width = 320;
    v.height = 240;
    v.zoom = 1.0;
    v.cam_x = 0;
    v.cam_y = 0;

    const GrnFile model = sample_model();
    TextureLookup lookup, lookup2;
    SoftRenderer r1(320, 240), r2(320, 240);
    scene::TexturePages pages1(r1, archive), pages2(r2, archive);
    scene::SceneModel m1(model, 1.0f), m2(model, 1.0f);
    m1.world_depth = true;
    m2.world_depth = true;
    r1.begin_frame(0xff101820u);
    r2.begin_frame(0xff101820u);
    const Image a = draw_sample(m1, r1, lookup, pages1, v, 0.25f, false, true);
    const Image b = draw_sample(m2, r2, lookup2, pages2, v, 0.25f, true, true);
    check(a.width == b.width && a.height == b.height && a.pixels == b.pixels,
          "Überblendung: zwischengespeicherte Pose zeichnet pixelgleich zur frisch berechneten Pose");
    check(m1.last_x0 == m2.last_x0 && m1.last_y0 == m2.last_y0 && m1.last_x1 == m2.last_x1 &&
              m1.last_y1 == m2.last_y1 && m1.last_triangles == m2.last_triangles,
          "Überblendung: Trefferrahmen und Dreieckszahl bleiben gleich");
    re::remove_file(tex_path);
}
