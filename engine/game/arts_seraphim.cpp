// Murkezz: the Seraphim's Combat Jump (1017) is replaced by the Horizon Slice, a spear sweep that stays on the spot.
// The record of 1017 in rules/art_tables.inc, its rune and its place in the loot keep their numbers; only the hero's
// executor changes. Creatures cast their weapon arts through CreatureSpells, which never asks art_style or this file,
// so an enemy that would use 1017 keeps the behaviour it had.
//
// Flow of a cast: the pose of the art plays from where she stands (no teleport, no arc). The enemies on the forward
// line are evaluated at once, on the first tick of the pose, and recorded in horizon_hit_, nearest first. A timed tick
// (Later::kind 10) then strikes exactly those recorded targets, each once, and ends the art. A walk, a click, a reset
// or a load that cuts the art drops the list and the tick (cancel_seraphim).
#include <algorithm>
#include <utility>
#include <vector>

#include "game/arts.h"
#include "game/arts_classes.h"
#include "game/combat.h"
#include "game/coords.h"
#include "game/game.h"
#include "game/session.h"
#include "rules/arts.h"

namespace sacred::game {
namespace {

constexpr uint16_t kHorizon = 1017;
constexpr int kHorizonKind = 10;    // Later::kind of the delayed damage tick
constexpr double kHitDelay = 0.25;  // seconds between the recorded sweep and the damage it does
constexpr double kHalfWidth = 90.0; // half the width of the line, in world units

}  // namespace

bool seraphim_motion(int id, int weapon_class, ArtMotion& m) {
    if (id != kHorizon) return false;
    m.style = ArtStyle::Special;
    m.slot = weapon_art_slot(id, weapon_class);  // 147: the art's own spear thrust, played without the flight
    m.rate = 1.0f;
    m.attack_speed = false;
    m.assumed = true;  // the Murkezz replacement, not a measured original animation
    return true;
}

bool HeroArts::horizon_active() const {
    return std::any_of(later_.begin(), later_.end(), [](const Later& l) { return l.kind == kHorizonKind; });
}

void HeroArts::cancel_seraphim() {
    if (!horizon_active() && horizon_hit_.empty()) return;
    later_.erase(std::remove_if(later_.begin(), later_.end(), [](const Later& l) { return l.kind == kHorizonKind; }),
                 later_.end());
    horizon_hit_.clear();
    if (action_.id == kHorizon) finish();
}

// The enemies on the forward line, recorded once per cast: nearest first, no creature twice. A wall does not stop the
// sweep — it is a cut on the spot like the hero's other line arts, not the flight the jump made.
void HeroArts::mark_horizon() {
    horizon_hit_.clear();
    const rules::WeaponArtRecord* record = rules::known_weapon_art(kHorizon);
    if (!record) return;
    const double length = rules::horizon_length(*record);
    if (length <= 0.0) return;
    const Hero& h = s_.game().hero();
    const double fx = action_.face_x, fy = action_.face_y;  // the pose faces the point of the order
    std::vector<std::pair<double, uint32_t>> found;
    for (const Creature& cr : s_.population().creatures()) {
        if (cr.gone || cr.floor != h.floor || !alive(cr.id) || !c_.attackable(cr.id)) continue;
        const double dx = cr.x - h.x, dy = cr.y - h.y;
        const double away = flat_length(dx, dy);
        if (away > length + kHalfWidth + 200.0) continue;  // before the tables are asked, as foes_within does
        const double body = double(s_.types().get(cr.type).hit_size);
        if (!rules::on_horizon_line(dx, dy, fx, fy, length, kHalfWidth + body)) continue;
        found.push_back({away, cr.id});
    }
    std::sort(found.begin(), found.end());
    for (const auto& f : found) horizon_hit_.push_back(f.second);
}

bool HeroArts::run_seraphim(double /*u*/, bool /*end*/) {
    Action& a = action_;
    if (a.id != kHorizon) return false;
    if (!a.acted) {  // the first tick of the pose: the line is recorded at once
        a.acted = true;
        start_regen();
        const Hero& h = s_.game().hero();
        mark_horizon();
        if (horizon_hit_.empty()) return true;  // nothing on the line: the pose simply ends
        Later hit;
        hit.at = now_ + kHitDelay;
        hit.kind = kHorizonKind;
        hit.key = kHorizon;
        hit.arg = a.level;
        hit.floor = h.floor;
        later_.push_back(hit);
        fx(ArtFx::Role::Self, h.x, h.y, h.floor, kHalfWidth, 0xffd0c090u, kHorizon);
    }
    return true;
}

void HeroArts::tick_seraphim() {
    const auto due = std::find_if(later_.begin(), later_.end(),
                                  [&](const Later& l) { return l.kind == kHorizonKind && now_ >= l.at; });
    if (due == later_.end()) return;
    const int level = due->arg;
    later_.erase(due);
    const rules::WeaponArtRecord* record = rules::known_weapon_art(kHorizon);
    const float factor = record ? rules::weapon_art_damage_factor(*record, level) : 1.0f;
    for (const uint32_t id : horizon_hit_) strike(id, factor, StrikeRoll::Rolled, kHorizon, level);
    horizon_hit_.clear();
    if (action_.id == kHorizon) finish();
}

}  // namespace sacred::game
