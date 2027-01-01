// Murkezz: the Seraphim's Combat Jump (1017) becomes the Horizon Slice (engine/game/arts_seraphim.cpp). The record of
// 1017, its rune and its place in the tables keep the original numbers; only the hero's executor changes. Creature
// arts run through CreatureSpells and never ask art_style, so nothing of the enemies moves.
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "art_fixture.h"
#include "game/savegame.h"
#include "rules/arts.h"
#include "rules/runes.h"

// The record of 1017 keeps its numbers, its images and its rune; the style alone is the new one.
SACRED_TEST(combat_arts_horizon_rules) {
    const rules::WeaponArtRecord* a = rules::known_weapon_art(1017);
    check(a && a->name == 8213 && a->launch == rules::kLaunchEnemy && a->distance == -330 && a->classes == 0x1 &&
              a->flags == 1,
          "1017 keeps its record: name 8213, on the target, distance -330, Seraphim only, not on horseback");
    check(a && rules::weapon_art_regeneration(*a, 1) == 15 && rules::weapon_art_damage_factor(*a, 1) == 2.0f &&
              rules::weapon_art_damage_factor(*a, 10) == 3.8f,
          "1017: 9 + 6 L seconds, damage factor 1.8 + 0.2 L as before");
    check(a && a->images[0] == 570 && a->images[1] == 571 && a->images[2] == 572,
          "1017 keeps the images 570 to 572 of the interface");
    check(game::art_style(1017) == game::ArtStyle::Special && rules::is_weapon_art(1017),
          "1017 is a weapon art with an executor of its own, no longer the jump");
    check(rules::art_kind_for(1017, rules::kSeraphim) == 2 && rules::art_kind_for(1017, rules::kGladiator) == 0,
          "1017 stays the Seraphim's weapon art; no other class knows it");
    check(rules::known_spell(1017) == nullptr, "no spell carries the id 1017, the creature side keeps its own ids");

    // The rune that teaches 1017 comes from the item tables and asks only for the record, so it still works.
    std::vector<HeroArt> arts;
    check(rules::read_rune(arts, 1017, rules::kSeraphim) && arts.size() == 1 && arts[0].id == 1017 &&
              arts[0].kind == 2 && arts[0].flags == 1,
          "the rune of 1017 still teaches the art (kind 2, from a rune)");
    check(!rules::read_rune(arts, 1017, rules::kDwarf), "no other class learns it from the same rune");
}

// The line of the slice: in front of the hero, within the reach, no farther than the half width off the axis.
SACRED_TEST(combat_arts_horizon_line) {
    check(rules::horizon_length(*rules::known_weapon_art(1017)) == 330.0, "the reach is the jump's former 330");
    check(rules::on_horizon_line(100, 0, 1, 0, 330, 90), "a foe straight ahead counts");
    check(rules::on_horizon_line(330, 0, 1, 0, 330, 90) && !rules::on_horizon_line(331, 0, 1, 0, 330, 90),
          "the reach is the border of the line");
    check(!rules::on_horizon_line(-100, 0, 1, 0, 330, 90), "a foe behind the hero is not on the line");
    check(!rules::on_horizon_line(0, 0, 1, 0, 330, 90), "the hero's own spot is no target");
    check(rules::on_horizon_line(100, 90, 1, 0, 330, 90) && !rules::on_horizon_line(100, 91, 1, 0, 330, 90),
          "the half width marks both sides of the line");
    check(rules::on_horizon_line(300, -90, 1, 0, 330, 90), "the far corner still counts");
    check(rules::on_horizon_line(0, 200, 0, 1, 330, 90) && !rules::on_horizon_line(200, 0, 0, 1, 330, 90),
          "facing north the same line runs north, not east");
    check(rules::on_horizon_line(200, 200, 0.7071067811865476, 0.7071067811865476, 330, 90),
          "a line turned by 45 degrees catches what lies on it");
}

// The slice stays on the spot, records what stands on the line and strikes each of them once, a moment later.
SACRED_TEST_DATA(combat_arts_horizon) {
    ArtFixture f(game_dir, 1);
    f.arts().learn_all();
    const uint32_t first_gob = f.goblin(2), second_gob = f.goblin(3), third_gob = f.goblin(4);
    const uint32_t beside_gob = f.goblin(2, 1);
    check(first_gob && second_gob && third_gob, "three foes for the line");
    // Placed by hand so the line is exact: three straight ahead within the reach of 330, one far beside it.
    const auto place = [&f](uint32_t id, double ahead, double side) {
        game::Creature* c = f.creature(id);
        if (!c) return;
        c->x = c->home_x = f.hero().x + ahead;
        c->y = c->home_y = f.hero().y + side;
        c->floor = c->home_floor = 0;
    };
    const double x = f.hero().x, y = f.hero().y;
    place(first_gob, 110, 0);
    place(second_gob, 220, 0);
    place(third_gob, 300, 0);
    place(beside_gob, 110, 250);

    // The sweep comes with the pose, the damage a moment later; until then nobody is hurt.
    f.recharge();
    const game::Creature* t = f.creature(first_gob);
    if (!t) return check(false, "the foe on the line is there");
    check(started(f.arts().make(1017, first_gob, t->x, t->y, 0)), "1017 starts");
    double swept = -1, hit = -1;
    bool moved = false;
    for (double time = 0; time < 6.0 && hit < 0; time += kDt) {
        f.run(kDt);
        if (swept < 0 && !f.arts().horizon_targets().empty()) swept = time;
        if (f.arts().strikes() > 0) hit = time;
        moved = moved || f.hero().x != x || f.hero().y != y;
    }
    check(!moved, "she never leaves her place, no teleport");
    check(swept >= 0 && hit > swept + 0.2,
          "the sweep at " + num(swept) + " s records, the damage follows at " + num(hit) + " s");
    check(f.arts().strikes() == 3, "three strikes, one per recorded target: " + std::to_string(f.arts().strikes()));
    check(f.lost(first_gob) > 0 && f.lost(second_gob) > 0 && f.lost(third_gob) > 0, "every foe on the line is hurt");
    check(f.lost(beside_gob) == 0, "the foe beside the line is untouched");
    check(f.arts().horizon_targets().empty() && !f.arts().busy(), "the recorded targets are done");

    // A second cast strikes the same three foes again, once each: the record is per cast.
    place(first_gob, 110, 0);
    place(second_gob, 220, 0);
    place(third_gob, 300, 0);
    f.heal(first_gob);
    f.heal(second_gob);
    f.heal(third_gob);
    f.recharge();
    t = f.creature(first_gob);
    if (!t) return check(false, "the foe on the line is still there");
    check(started(f.arts().make(1017, first_gob, t->x, t->y, 0)), "1017 starts again");
    for (double time = 0; time < 6.0 && f.arts().busy(); time += kDt) f.run(kDt);
    check(f.arts().strikes() == 3 && f.lost(first_gob) > 0 && f.lost(second_gob) > 0 && f.lost(third_gob) > 0,
          "the second cast strikes the three again, once each");

    // A click that cuts the pose drops the recorded targets: the delayed damage never comes.
    again(f);
    const uint32_t cut_gob = f.goblin(2);
    place(cut_gob, 110, 0);
    f.recharge();
    t = f.creature(cut_gob);
    if (!t) return check(false, "the foe of the third cast is there");
    check(started(f.arts().make(1017, cut_gob, t->x, t->y, 0)), "a third cast starts");
    for (double time = 0; time < 6.0 && f.arts().horizon_targets().empty(); time += kDt) f.run(kDt);
    check(!f.arts().horizon_targets().empty(), "the sweep recorded its target");
    f.arts().cancel_order();
    check(f.arts().horizon_targets().empty() && !f.arts().busy(), "the cancelled slice forgets its targets");
    f.run(1.0);
    check(f.lost(cut_gob) == 0, "a cancelled slice hurts nobody");

    // The pending tick and its targets are in the save: after loading, the damage still comes.
    again(f);
    const uint32_t saved_gob = f.goblin(2);
    place(saved_gob, 110, 0);
    f.recharge();
    t = f.creature(saved_gob);
    if (!t) return check(false, "the foe of the saved cast is there");
    check(started(f.arts().make(1017, saved_gob, t->x, t->y, 0)), "a fourth cast starts");
    for (double time = 0; time < 6.0 && f.arts().horizon_targets().empty(); time += kDt) f.run(kDt);
    check(f.lost(saved_gob) == 0 && !f.arts().horizon_targets().empty(), "recorded, not struck yet");
    const std::vector<uint8_t> state = game::save_session(*f.s);
    f.arts().reset();
    std::string err;
    check(game::load_session_state(*f.s, ByteView{state.data(), state.size()}, &err), "load: " + err);
    check(f.arts().horizon_targets() == std::vector<uint32_t>{saved_gob}, "the recorded target is back");
    for (double time = 0; time < 2.0 && f.arts().busy(); time += kDt) f.run(kDt);
    check(f.lost(saved_gob) > 0, "the saved slice strikes after loading");
}
