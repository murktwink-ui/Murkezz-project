// PR Actor-Rendering (Schritte 1-5): Culling ganzer Actor, Pufferwiederverwendung, Screen-Koordinaten-Cache,
// Licht-Cache und Schatten aus den gehäuten Ecken. Der Test prüft, dass die Übertragung der Actor-Darstellung
// das Bild nicht verändert: eine Szene mit 20+ Actor und großem Boden wird mit actor_perf an und aus mehrmals
// gezeichnet, die Bilder müssen Pixel für Pixel gleich sein (MSVC /WX, Windows-Only-Build; genau wie der
// Pixel-Diff des Orakel-Tests, tests/test_scene_oracle.cpp).
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "assets/texture.h"
#include "assets/vfs.h"
#include "check.h"
#include "core/image_file.h"
#include "game/session.h"
#include "gfx/soft_renderer.h"
#include "model/mdl.h"
#include "scene/actor_scene.h"
#include "scene/scene_model.h"
#include "scene/world_scene.h"
#include "world/world.h"

using namespace sacred;
using sacred::test::check;

namespace {

int max_channel_diff(uint32_t a, uint32_t b) {
    int m = 0;
    for (int s = 0; s < 24; s += 8) m = (std::max)(m, std::abs(int((a >> s) & 255) - int((b >> s) & 255)));
    return m;
}

// Eine Szene wie im Spiel: Session der ersten Ebene, Held in der Mitte, 24 Actor ringsum (Schritt 1: nicht alle
// liegen auf dem Bildschirm). Größer Boden: draw_statics bleibt an (Boden und Welt-Sortierung unberührt).
struct ActorRing {
    Vfs vfs;
    std::unique_ptr<game::GameSession> s;
    std::unique_ptr<WorldData> world;
    std::unique_ptr<SoftRenderer> soft;
    std::unique_ptr<scene::TexturePages> pages;
    std::unique_ptr<scene::ActorModels> cache;
    std::unique_ptr<scene::ActorScene> actors;
    std::unique_ptr<scene::WorldScene> scene;
    game::View view;
    int32_t type = -1;

    explicit ActorRing(const std::string& game_dir) : vfs(game_dir, "") {
        game::SessionConfig cfg;
        s = std::make_unique<game::GameSession>(vfs, cfg);
        s->load_all();
        world = std::make_unique<WorldData>(vfs);
        soft = std::make_unique<SoftRenderer>(1024, 768);
        pages = std::make_unique<scene::TexturePages>(*soft, world->textures, 1024);
        TextureLookup lookup;
        lookup.add_archive(&world->textures);
        ModelPak models(vfs.require("PAK/models.pak"));
        cache = std::make_unique<scene::ActorModels>(models);
        cache->set_load_per_frame(1000);
        actors = std::make_unique<scene::ActorScene>(*s, *cache, lookup, *pages);
        scene = std::make_unique<scene::WorldScene>(*soft, *world, s->store(), *pages);
        view = view_default();
        scene->pump(view);
    }

    game::View view_default() {
        game::View v;
        v.width = 1024;
        v.height = 768;
        v.zoom = 1;
        const game::Hero& h = s->game().hero();
        game::OriginalCamera camera;
        camera.follow(h.x, h.y, s->game().hero_height());
        v.cam_x = camera.x;
        v.cam_y = camera.y;
        return v;
    }

    // 24 Actor um den Helden, abwechselnd nah und weiter: die weiteren liegen teils außerhalb des Bildes.
    void spawn() {
        const game::Hero& h = s->game().hero();
        const game::CellPos home = h.cell();
        if (type < 0) {
            const game::Creature* first = nullptr;
            for (const game::Creature& c : s->population().creatures())
                if (c.type > 0 && (!first || c.type < first->type)) first = &c;
            type = first ? first->type : 679;  // Novizin: menschliches Modell, vorhandene Kreaturart
        }
        game::Population& pop = s->population();
        for (int k = 0; k < 24; ++k) {
            game::Creature c;
            c.id = pop.next_id();
            c.type = type;
            // Ring in zwei Schichten: 6 und 10 Zellen Abstand, gleichverteilt über die Seiten.
            const int ring = k % 2 == 0 ? 6 : 10;
            const int step = k / 2;
            const double ang = 2.0 * 3.14159265358979323846 * double(step) / 12.0;
            const double ux = game::cell_center_units(home.x) + double(ring) * std::cos(ang);
            const double uy = game::cell_center_units(home.y) + double(ring) * std::sin(ang);
            c.x = ux;
            c.y = uy;
            c.floor = home.floor;
            c.dir_x = 1;
            c.dir_y = 1;
            c.stride = game::Stride::Stand;
            c.home_x = ux;
            c.home_y = uy;
            c.home_floor = home.floor;
            pop.add_creature(c);
        }
        view = view_default();
    }
};

// Ein Bild der Szene: Sektoren pumpen, Actor sammeln, Boden und Actor zeichnen.
Image draw_frame(ActorRing& ring, const game::View& v, scene::ActorSceneStats& stats) {
    ring.scene->pump(v);
    std::vector<scene::SceneObject> objects;
    ring.cache->begin_frame(1.0);
    ring.actors->collect(v, 1.0, objects);
    const scene::ActorSceneStats got = ring.actors->stats();
    stats = got;
    Image img;
    ring.soft->begin_frame(0xff000000u);
    ring.scene->render(v, 0.0, objects);
    ring.soft->end_frame(&img);
    return img;
}

}  // namespace

SACRED_TEST_DATA(actor_perf_same_pixels) {
    ActorRing ring(game_dir);
    ring.spawn();

    // Drei Einstellungen: die Standard-Kamera, dieselbe noch einmal (Cache warm, Schritt 3) und eine verschobene
    // Kamera (Schlüsselwechsel, Schritt 1 und 3). Bei jeder: actor_perf an und aus, Bilder müssen gleich sein.
    game::View shifted = ring.view;
    shifted.cam_x += 400;
    shifted.cam_y -= 300;
    game::View zoomed = ring.view;
    zoomed.zoom = 0.75;

    const game::View views[] = {ring.view, ring.view, shifted, zoomed};
    for (const game::View& v : views) {
        scene::SceneModel::set_actor_perf(true);
        scene::ActorSceneStats on_stats;
        const Image with = draw_frame(ring, v, on_stats);
        // Zweite Runde: dieselben Actor, gleiche Pose — der Cache (Schritt 3) und der Schatten-Cache (Schritt 5)
        // kommen zum Zug, das Bild darf sich nicht ändern.
        const Image with_again = draw_frame(ring, v, on_stats);
        scene::SceneModel::set_actor_perf(false);
        scene::ActorSceneStats off_stats;
        const Image without = draw_frame(ring, v, off_stats);
        const Image without_again = draw_frame(ring, v, off_stats);

        check(with.width == without.width && with.height == without.height, "beide Bilder gleiche Größe");
        if (with.width != without.width || with.height != without.height) return;
        int worst = 0, bad = 0;
        for (size_t i = 0; i < with.pixels.size(); ++i) {
            const int d = max_channel_diff(with.pixels[i], without.pixels[i]);
            worst = (std::max)(worst, d);
            bad += d > 0 ? 1 : 0;
        }
        check(bad == 0, "actor_perf an/aus: " + std::to_string(bad) + " Pixel unterscheiden sich (höchster " +
                            std::to_string(worst) + ")");
        int worst_again = 0, bad_again = 0;
        for (size_t i = 0; i < with_again.pixels.size(); ++i) {
            const int d = max_channel_diff(with_again.pixels[i], without_again.pixels[i]);
            worst_again = (std::max)(worst_again, d);
            bad_again += d > 0 ? 1 : 0;
        }
        check(bad_again == 0, "zweite Runde (Cache warm): " + std::to_string(bad_again) +
                                  " Pixel unterscheiden sich (höchster " + std::to_string(worst_again) + ")");
        // Nicht Pixel-leer: die Actor wurden gezeichnet (sonst wäre die Prüfung trivial erfüllt).
        check(on_stats.creatures > 0, "Actor wurden gezeichnet: " + std::to_string(on_stats.creatures));
        check(on_stats.missing_models == 0, "alle Modelle geladen: " + std::to_string(on_stats.missing_models));
    }
    scene::SceneModel::set_actor_perf(true);
}
