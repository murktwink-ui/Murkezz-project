// Murkezz Bard prototype arts. Class 2 is the Gladiator in the original tables, so these replacements have their own
// dispatch and must stay separate from both the original Gladiator executors and creature spell art 1003.
#include <algorithm>
#include <cmath>
#include <optional>

#include "game/arts.h"
#include "game/arts_classes.h"
#include "game/combat.h"
#include "game/coords.h"
#include "game/game.h"
#include "game/hero_character.h"
#include "game/path.h"
#include "game/session.h"
#include "game/terrain.h"
#include "rules/arts.h"

namespace sacred::game {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kChainFirstAt = 0.25;
constexpr double kChainInterval = 0.22;
constexpr double kSongAt = 0.35;
constexpr uint32_t kSongBlue = 0xff60a8ffu;

bool bard_art(int id) {
    return id == 1003 || id == 1057;
}

}  // namespace

bool bard_motion(int id, int /*weapon_class*/, ArtMotion& m) {
    if (!bard_art(id)) return false;
    m.style = ArtStyle::Special;
    m.slot = id == 1003 ? 144 : 149;
    m.rate = 1.0f;
    m.attack_speed = false;
    m.assumed = true;  // prototype motion choice, not a measured original Bard animation
    return true;
}

ArtOrder HeroArts::may_make_bard(uint16_t id, const Creature* t) const {
    if (id == 1057) return effect_left(id) > 0 ? ArtOrder::Locked : ArtOrder::Started;
    if (id != 1003) return ArtOrder::Started;
    const Hero& h = s_.game().hero();
    if (!t || !alive(t->id) || t->floor != h.floor ||
        flat_length(h.x - t->x, h.y - t->y) > rules::bard_chain_first_range())
        return ArtOrder::NoTarget;
    if (!straight_line(s_.terrain(), h.cell(), CellPos{t->cell_x(), t->cell_y(), -1}, nullptr))
        return ArtOrder::Refused;
    return ArtOrder::Started;
}

bool HeroArts::chain_active() const {
    return std::any_of(later_.begin(), later_.end(), [](const Later& l) { return l.kind == 9 && l.key == 1003; });
}

void HeroArts::cancel_bard() {
    const bool chain = chain_active();
    const bool casting = action_.id == 1003 || action_.id == 1057;
    if (!chain && !casting) return;
    later_.erase(std::remove_if(later_.begin(), later_.end(), [](const Later& l) { return l.kind == 9; }),
                 later_.end());
    bard_chain_hit_.clear();
    if (action_.id == 1057) {
        effects_.erase(std::remove_if(effects_.begin(), effects_.end(),
                                      [](const Effect& e) { return e.key == 1057; }),
                       effects_.end());
        apply_boost();
    }
    finish();
}

void HeroArts::chain_teleport(const Later& leap) {
    Game& g = s_.game();
    const Hero& h = g.hero();
    Creature* target = alive(leap.goal) ? c_.creature(leap.goal) : nullptr;
    auto stop = [&] {
        bard_chain_hit_.clear();
        if (action_.id == 1003) finish();
    };
    if (!target || target->floor != h.floor || !c_.attackable(target->id) ||
        std::find(bard_chain_hit_.begin(), bard_chain_hit_.end(), target->id) != bard_chain_hit_.end()) {
        stop();
        return;
    }

    // Land beside the target, never inside its body. Every candidate must be walkable and reachable by a straight
    // line from the hero's current position; if none is valid, the chain ends instead of striking through terrain.
    const double toward = std::atan2(h.y - target->y, h.x - target->x);
    std::optional<std::pair<double, double>> landing;
    for (const double radius : {80.0, 110.0, 140.0}) {
        for (int i = 0; i < 16 && !landing; ++i) {
            const double angle = toward + (i % 2 ? -1.0 : 1.0) * ((i + 1) / 2) * kPi / 8.0;
            const double x = target->x + radius * std::cos(angle);
            const double y = target->y + radius * std::sin(angle);
            const CellPos cell{unit_to_cell(x), unit_to_cell(y), h.floor};
            if (s_.terrain().walkable(cell.x, cell.y, h.floor) &&
                straight_line(s_.terrain(), h.cell(), cell, nullptr))
                landing = std::make_pair(x, y);
        }
        if (landing) break;
    }
    if (!landing) {
        stop();
        return;
    }

    const double from_x = h.x, from_y = h.y;
    fx(ArtFx::Role::Self, from_x, from_y, h.floor, 55.0, kSongBlue, kBardChainFx);
    g.stop();
    g.move_hero(landing->first, landing->second);
    g.lift_hero(0);
    g.face(target->x - landing->first, target->y - landing->second);
    fx(ArtFx::Role::There, landing->first, landing->second, h.floor, 55.0, kSongBlue, kBardChainFx);

    const rules::WeaponArtRecord* record = rules::known_weapon_art(1003);
    if (!record) {
        stop();
        return;
    }
    const uint32_t target_id = target->id;
    const double tx = target->x, ty = target->y;
    const int floor = target->floor;
    const CellPos target_cell{target->cell_x(), target->cell_y(), -1};
    bard_chain_hit_.push_back(target_id);
    strike(target_id, rules::bard_chain_damage(*record, leap.arg), StrikeRoll::Rolled, kBardChainFx, leap.arg);

    // type counts the targets still to visit after this one. The next target is chosen from the struck target's
    // position, nearest first, and no creature occurs twice in bard_chain_hit_ (also restored from a save).
    if (leap.type > 0) {
        for (const uint32_t id : foes_within(tx, ty, rules::bard_chain_range(leap.arg), FoeReach::Center)) {
            if (std::find(bard_chain_hit_.begin(), bard_chain_hit_.end(), id) != bard_chain_hit_.end()) continue;
            const Creature* next = c_.creature(id);
            if (!next || next->floor != floor ||
                !straight_line(s_.terrain(), target_cell, CellPos{next->cell_x(), next->cell_y(), -1}, nullptr))
                continue;
            Later following;
            following.at = now_ + kChainInterval;
            following.kind = 9;
            following.key = 1003;
            following.goal = id;
            following.type = leap.type - 1;
            following.arg = leap.arg;
            following.floor = floor;
            later_.push_back(following);
            return;
        }
    }
    bard_chain_hit_.clear();
}

bool HeroArts::run_bard(double u, bool end) {
    Action& a = action_;
    if (a.id != 1003 && a.id != 1057) return false;
    const Hero& h = s_.game().hero();
    if (a.id == 1003) {
        if (!a.acted && (u >= kChainFirstAt || end)) {
            a.acted = true;
            start_regen();
            Later first;
            first.at = now_;
            first.kind = 9;
            first.key = 1003;
            first.goal = a.target;
            first.type = rules::bard_chain_targets(a.level) - 1;
            first.arg = a.level;
            first.floor = h.floor;
            chain_teleport(first);
        }
        return true;
    }

    if (!a.acted && (u >= kSongAt || end)) {
        a.acted = true;
        start_regen();
        const rules::WeaponArtRecord* record = rules::known_weapon_art(1057);
        if (record) {
            Effect e;
            e.key = 1057;
            e.level = a.level;
            e.from = now_;
            e.until = now_ + rules::bard_song_duration(*record, a.level);
            e.speed = rules::bard_song_speed(*record, a.level);
            add_effect(e);  // replaces only key 1057; Lute Song 68 keeps its own independent effect
            fx(ArtFx::Role::Self, h.x, h.y, h.floor, rules::bard_song_radius(*record, a.level), kSongBlue, 1057);
        }
    }
    return true;
}

void HeroArts::tick_bard() {
    for (size_t i = 0; i < later_.size();) {
        if (later_[i].kind != 9 || later_[i].key != 1003 || now_ < later_[i].at) {
            ++i;
            continue;
        }
        const Later leap = later_[i];
        later_.erase(later_.begin() + std::ptrdiff_t(i));
        chain_teleport(leap);
        break;  // at most one teleport in a world tick; the next one has its own saved timestamp
    }
}

void HeroArts::sync_bard_auras() {
    const Hero& h = s_.game().hero();
    for (const Effect& e : effects_) {
        if ((e.key != 68 && e.key != 1057) || e.from > now_ || now_ >= e.until) continue;
        double radius = 120.0;  // presentation radius of the existing Lute Song; its gameplay is unchanged
        if (e.key == 1057)
            if (const rules::WeaponArtRecord* record = rules::known_weapon_art(1057))
                radius = rules::bard_song_radius(*record, e.level);
        ArtVisual v;
        v.kind = ArtVisual::Kind::Aura;
        v.x = h.x;
        v.y = h.y;
        v.floor = h.floor;
        v.radius = radius;
        v.lift = 12.0;
        v.color = kSongBlue;
        v.age = now_;
        v.life = e.until;
        v.art = e.key;
        visuals_.push_back(v);
    }
}

}  // namespace sacred::game
