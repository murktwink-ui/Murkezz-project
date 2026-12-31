// Tooltips of the combat arts and of the skills (docs/module-hud.md "Tooltip", mods/murkezz-mod/README.md "Texte").
// The words come from global.res by their number where the game has them; the description comes from a key of its own
// (ART_DESC_<id>, SKILL_DESC_<id>), which a mod writes into text/<language>.txt. A text file turns "\n" into a line
// break, so a description may bring paragraphs of its own; everything else breaks at the width of the box.
#include "hud/hud_text.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "game/arts.h"
#include "gamedata/text.h"
#include "rules/arts.h"
#include "ui/text.h"

namespace sacred::hud {
namespace {

constexpr uint32_t kWhite = 0xffffffffu;
constexpr uint32_t kGrey = 0xffb8b8b8u;
constexpr uint32_t kYellowish = 0xffffffa0u;
constexpr uint32_t kMissing = 0xffff9090u;

// Words of global.res this tooltip uses: level (1070, as in the item tooltip), regeneration (1107, as in the combo
// tooltip of a bar slot), damage (1176) and the unit of a time (1146, behind the value like there).
constexpr uint32_t kLevelText = 1070, kRegenerationText = 1107, kDamageText = 1176, kSecondsText = 1146;
constexpr uint32_t kSkillNameText = 9399;   // name of skill id: 9399 + id
constexpr uint32_t kSkillDescText = 9499;   // description of skill id in the game's own data
constexpr uint32_t kNewSkillText = 1099;    // the open row "choose a new skill"

std::string text_of(const TextTable& texts, uint32_t number) { return texts.text_by_number(number); }

// Placeholder of a description nobody wrote: it names the key a mod has to add, so it reads as a to-do and not as a
// missing text.
std::string placeholder(const std::string& key) { return "[" + key + "]"; }

// "word: value", the value alone when the game has no word for it.
std::string param(const std::string& word, const std::string& value) {
    return word.empty() ? value : word + ": " + value;
}

// A whole number of seconds as the tooltips show it ("9s", "1.5s"), never "9.0s".
std::string seconds(const TextTable& texts, float value) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", double(value));
    std::string number = buf;
    if (number.size() > 2 && number.compare(number.size() - 2, 2, ".0") == 0) number.resize(number.size() - 2);
    std::string unit = text_of(texts, kSecondsText);
    if (unit.empty()) unit = "s";
    return number + unit;
}

// The parts of the parameter line joined the way the tooltips read: "Level: 1  Regeneration: 9s  Damage: +125%".
std::string joined(const std::vector<std::string>& parts) {
    std::string out;
    for (const std::string& p : parts) {
        if (p.empty()) continue;
        if (!out.empty()) out += "  ";
        out += p;
    }
    return out;
}

// Parameters of a weapon art: level and regeneration, then its damage. The two Murkezz replacements show their own
// mechanics instead of claiming that a teleport chain or a speed aura is one ordinary weapon strike.
std::vector<std::string> weapon_art_params(const TextTable& texts, const rules::WeaponArtRecord& a, int level) {
    const int l = std::max(1, level);
    std::vector<std::string> parts = {param(text_of(texts, kLevelText), std::to_string(l)),
                                      param(text_of(texts, kRegenerationText),
                                            seconds(texts, rules::weapon_art_regeneration(a, l)))};
    auto word = [&](const char* key, const char* fallback) {
        const std::string out = texts.text_by_name(key);
        return out.empty() ? std::string(fallback) : out;
    };
    if (a.id == 1003) {
        const int damage = rules::art_percent(rules::bard_chain_damage(a, l));
        parts.push_back(param(word("UI_ART_TARGETS", "Targets"), std::to_string(rules::bard_chain_targets(l))));
        parts.push_back(param(word("UI_ART_RANGE", "Range"),
                              std::to_string(int(std::lround(rules::bard_chain_range(l))))));
        parts.push_back(param(text_of(texts, kDamageText), "+" + std::to_string(damage) + "%"));
    } else if (a.id == 1057) {
        const int speed = rules::art_percent(1.0f + rules::bard_song_speed(a, l));
        parts.push_back(param(word("UI_ART_DURATION", "Duration"),
                              seconds(texts, rules::bard_song_duration(a, l))));
        parts.push_back(param(word("UI_ART_SPEED", "Speed"), "+" + std::to_string(speed) + "%"));
        parts.push_back(param(word("UI_ART_RADIUS", "Radius"),
                              std::to_string(int(std::lround(rules::bard_song_radius(a, l))))));
    } else {
        const int percent = rules::art_percent(rules::weapon_art_damage_factor(a, l));
        parts.push_back(param(text_of(texts, kDamageText), "+" + std::to_string(percent) + "%"));
    }
    return parts;
}

// Parameters of a spell: level, the time to be ready, and the duration its first value holds (0: a spell without one,
// an arrow of the Seraphim for example). "Duration" is no word of global.res that this engine knows; UI_ART_DURATION
// lets a mod name it, the English word stands in otherwise.
std::vector<std::string> spell_params(const TextTable& texts, const rules::SpellRecord& s, int level) {
    const int l = std::max(1, level);
    std::vector<std::string> parts = {
        param(text_of(texts, kLevelText), std::to_string(l)),
        param(text_of(texts, kRegenerationText), seconds(texts, rules::spell_regeneration(s, l)))};
    const int duration = rules::spell_value(s, 0, l);
    if (duration > 0) {
        std::string word = texts.text_by_name("UI_ART_DURATION");
        if (word.empty()) word = "Duration";
        parts.push_back(param(word, seconds(texts, float(duration))));
    }
    return parts;
}

// The description of a skill without a placeholder: SKILL_DESC_<id>, else the game's own text (9499 + id). Empty when
// there is neither.
std::string skill_desc_text(const TextTable& texts, int id) {
    if (id <= 0) return "";
    std::string out = texts.text_by_name(skill_desc_key(id));
    if (!out.empty()) return out;
    return text_of(texts, kSkillDescText + uint32_t(id));
}

// The name of an art as the tooltip shows it: the text of its record, the remaining regeneration behind it while it
// runs. Empty without a name text, the tooltip then starts with the description.
std::string art_name(const TextTable& texts, int id, float remaining) {
    const int name = game::art_name_text(id);
    std::string out = name > 0 ? text_of(texts, uint32_t(name)) : std::string();
    if (remaining > 0.01f) {
        if (!out.empty()) out += " ";
        out += "(" + seconds(texts, std::ceil(remaining)) + ")";
    }
    return out;
}

}  // namespace

std::string art_desc_key(int id) { return "ART_DESC_" + std::to_string(id); }

std::string skill_desc_key(int id) { return "SKILL_DESC_" + std::to_string(id); }

std::string art_description(const TextTable& texts, int id) {
    std::string out = texts.text_by_name(art_desc_key(id));
    if (!out.empty()) return out;
    // The first version of the mod wrote the descriptions of its two arts as plain numbers above every space of ids
    // of the game (< 32768, see text/us.txt); these keys stay so that the tooltips keep what they had.
    uint32_t legacy = 0;
    if (id == 1055) legacy = 60003;
    if (id == 68) legacy = 60004;
    return legacy ? text_of(texts, legacy) : std::string();
}

std::string skill_description(const TextTable& texts, int id) {
    const std::string out = skill_desc_text(texts, id);
    return out.empty() && id > 0 ? placeholder(skill_desc_key(id)) : out;
}

std::vector<TipLine> art_tooltip(const TextTable& texts, int id, int level, float remaining) {
    std::vector<TipLine> out;
    const std::string name = art_name(texts, id, remaining);
    if (!name.empty()) out.push_back({name, kWhite});
    const std::string desc = art_description(texts, id);
    if (!desc.empty()) out.push_back({desc, kGrey});
    std::vector<std::string> params;
    if (const rules::WeaponArtRecord* a = rules::known_weapon_art(id))
        params = weapon_art_params(texts, *a, level);
    else if (const rules::SpellRecord* s = rules::known_spell(id))
        params = spell_params(texts, *s, level);
    const std::string line = joined(params);
    if (!line.empty()) out.push_back({line, kYellowish});
    return out;
}

std::vector<TipLine> skill_tooltip(const TextTable& texts, int id, int level) {
    std::vector<TipLine> out;
    const std::string name = id > 0 ? text_of(texts, kSkillNameText + uint32_t(id)) : std::string();
    if (!name.empty()) out.push_back({name, kWhite});
    std::string desc = skill_desc_text(texts, id);
    const bool missing = desc.empty();
    if (missing) desc = placeholder(skill_desc_key(id));
    out.push_back({desc, missing ? kMissing : kGrey});
    if (level > 0) out.push_back({param(text_of(texts, kLevelText), std::to_string(level)), kYellowish});
    return out;
}

std::vector<TipLine> new_skill_tooltip(const TextTable& texts) {
    std::vector<TipLine> out;
    const std::string name = text_of(texts, kNewSkillText);
    if (!name.empty()) out.push_back({name, kWhite});
    std::string desc = texts.text_by_name("SKILL_DESC_NEW");
    const bool missing = desc.empty();
    if (missing) desc = placeholder("SKILL_DESC_NEW");
    out.push_back({desc, missing ? kMissing : kGrey});
    return out;
}

std::vector<TipLine> wrap_tip_lines(const std::vector<TipLine>& lines, float width,
                                    const std::function<float(const std::string&)>& measure) {
    std::vector<TipLine> out;
    for (const TipLine& line : lines)
        for (const std::string& part : wrap_text(line.text, width, measure)) out.push_back({part, line.color});
    return out;
}

}  // namespace sacred::hud
