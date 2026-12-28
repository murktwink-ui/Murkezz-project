// Tooltips of the combat arts and of the skills (engine/hud/art_skill_tip.cpp, mods/murkezz-mod/README.md
// "Texte"): the choice of the description text (ART_DESC_<id>, SKILL_DESC_<id>, the numeric keys of the first mod
// version, the game's own texts and the placeholder) and the line breaks of a long description. Everything runs on a
// text table built from the mod's own text/us.txt, so no game data is needed; the tooltip words (1070, 1107, 1146,
// 1176) are written into that table by the test, the game's global.res has them.
#include <string>
#include <utility>
#include <vector>

#include "check.h"
#include "core/file.h"
#include "gamedata/text.h"
#include "hud/hud_text.h"
#include "mods/mod_set.h"
#include "rules/arts.h"
#include "ui/text.h"

using namespace sacred;
using sacred::test::check;

namespace {

std::vector<std::pair<uint32_t, std::string>> mod_entries() {
    const std::string path = std::string(SACRED_SOURCE_DIR) + "/mods/murkezz-mod/text/us.txt";
    const std::vector<uint8_t> raw = read_file(path);
    std::vector<std::string> errors;
    std::vector<std::pair<uint32_t, std::string>> out;
    for (const auto& kv : parse_mod_texts(std::string(raw.begin(), raw.end()), &errors))
        out.emplace_back(TextTable::key_id(kv.first), kv.second);
    check(errors.empty(), "text/us.txt des Mods liest sich ohne Fehler");
    return out;
}

// Die Texte des Mods, dazu die Wörter, die der Tooltip aus global.res nimmt (in der Reihenfolge der Datei, damit ein
// Schlüssel aus dem Mod ihn ersetzt).
TextTable texts_with_words(const std::vector<std::pair<uint32_t, std::string>>& extra = {}) {
    TextTable table;
    std::vector<std::pair<uint32_t, std::string>> list = mod_entries();
    for (const auto& kv : extra) list.push_back(kv);
    for (const auto& kv :
         {std::make_pair(TextTable::key_id("1070"), std::string("Level")),
          std::make_pair(TextTable::key_id("1107"), std::string("Regeneration")),
          std::make_pair(TextTable::key_id("1146"), std::string("s")),
          std::make_pair(TextTable::key_id("1176"), std::string("Damage")),
          std::make_pair(TextTable::key_id("1099"), std::string("Choose a new skill"))})
        list.push_back(kv);
    table.set_texts(list);
    return table;
}

// Ein virtuelles Pixel je Byte: genug, um Umbruch und Grenzen zu prüfen, ohne Schriften zu rastern.
float chars(const std::string& s) { return float(s.size()); }

bool has_line(const std::vector<hud::TipLine>& lines, const std::string& text) {
    for (const hud::TipLine& l : lines)
        if (l.text == text) return true;
    return false;
}

std::string find_line(const std::vector<hud::TipLine>& lines, const std::string& start) {
    for (const hud::TipLine& l : lines)
        if (l.text.rfind(start, 0) == 0) return l.text;
    return "";
}

}  // namespace

// Die Schlüssel beider Schemata und die Reihenfolge, in der die Beschreibung gewählt wird.
SACRED_TEST(hud_art_skill_desc_keys) {
    check(hud::art_desc_key(1055) == "ART_DESC_1055" && hud::art_desc_key(68) == "ART_DESC_68",
          "Kunst: ART_DESC_<id>");
    check(hud::skill_desc_key(2) == "SKILL_DESC_2" && hud::skill_desc_key(33) == "SKILL_DESC_33",
          "Fertigkeit: SKILL_DESC_<id>");

    const TextTable mod = texts_with_words();
    const std::string first = mod.text_by_number(60003), song = mod.text_by_number(60004);
    check(!first.empty() && !song.empty(), "die Beschreibungen 60003/60004 stehen in text/us.txt des Mods");
    check(hud::art_description(mod, 1055) == first && hud::art_description(mod, 68) == song,
          "1055 und 68 zeigen 60003/60004: der Tooltip fällt auf die Zahlen der ersten Mod-Version zurück");
    check(hud::art_description(mod, 1001).empty(), "ohne eigenen Schlüssel und ohne Zahlen bleibt eine Kunst ohne "
                                                   "Beschreibung, ihr Tooltip bleibt wie bisher");

    TextTable own = texts_with_words({std::make_pair(TextTable::key_id("ART_DESC_1055"), std::string("Eigener Text")),
                                      std::make_pair(TextTable::key_id("ART_DESC_1001"), std::string("Hardhit"))});
    check(hud::art_description(own, 1055) == "Eigener Text", "ART_DESC_1055 gewinnt vor 60003");
    check(hud::art_description(own, 1001) == "Hardhit", "eine Kunst ohne Zahlen bekommt ihren Text aus ART_DESC_1001");
}

// Fertigkeiten: SKILL_DESC_<id>, sonst die Beschreibung des Spiels (9499 + id), sonst eine verständliche Lücke.
SACRED_TEST(hud_skill_desc_choice) {
    const TextTable mod = texts_with_words();
    const std::string weapon_lore = mod.text_by_name("SKILL_DESC_2");
    check(weapon_lore.rfind("Weapon Lore", 0) == 0, "SKILL_DESC_2 ist der Testtext für Weapon Lore");
    check(weapon_lore.find('\n') != std::string::npos, "der Escape \\n im Text des Mods wird ein Zeilenumbruch");
    check(hud::skill_description(mod, 2) == weapon_lore &&
              hud::skill_description(mod, 25).rfind("Concentration", 0) == 0,
          "die Fertigkeiten 2 und 25 zeigen SKILL_DESC_2/SKILL_DESC_25");

    TextTable game = texts_with_words({std::make_pair(TextTable::key_id("9502"), std::string("Originaltext 3")),
                                       std::make_pair(TextTable::key_id("SKILL_DESC_5"), std::string("Modtext 5"))});
    check(hud::skill_description(game, 3) == "Originaltext 3",
          "ohne SKILL_DESC_3 nimmt der Tooltip die Beschreibung des Spiels (9499 + id)");
    check(hud::skill_description(game, 5) == "Modtext 5", "SKILL_DESC_5 gewinnt vor dem Originaltext 9504");
    check(hud::skill_description(game, 7) == "[SKILL_DESC_7]",
          "ohne beide Texte steht der fehlende Schlüssel als Platzhalter im Tooltip");

    const std::vector<hud::TipLine> tip = hud::skill_tooltip(game, 7, 3);
    check(has_line(tip, "[SKILL_DESC_7]"), "der Platzhalter steht als eigene Zeile im Tooltip");
    check(find_line(tip, "Level: 3") == "Level: 3", "der Tooltip nennt die Stufe der Fertigkeit");
    check(hud::skill_tooltip(game, 2, 1).size() == 2 && has_line(hud::skill_tooltip(game, 2, 1), weapon_lore),
          "mit Beschreibung: Name (9399 + id fehlt hier) und die Beschreibung");
    check(has_line(hud::new_skill_tooltip(game), mod.text_by_name("SKILL_DESC_NEW")),
          "die offene Zeile für eine neue Fertigkeit zeigt SKILL_DESC_NEW");
    TextTable bare;
    check(has_line(hud::new_skill_tooltip(bare), "[SKILL_DESC_NEW]"),
          "ohne SKILL_DESC_NEW steht dort der Platzhalter");
}

// Werkzeuge des Tooltips einer Kunst: Name mit Restzeit, Beschreibung, eine Zeile mit den Werten der Regeln.
SACRED_TEST(hud_art_tooltip_values) {
    const TextTable texts = texts_with_words();
    const std::vector<hud::TipLine> rapier = hud::art_tooltip(texts, 1055, 1, 0.0f);
    check(find_line(rapier, hud::art_description(texts, 1055)) == hud::art_description(texts, 1055),
          "1055 zeigt seine Beschreibung");
    check(has_line(rapier, "Level: 1  Regeneration: 9s  Damage: +125%"),
          "1055 auf Stufe 1: 6 + 3 s Wartezeit, Schadensfaktor 2,25 als +125 %");
    check(has_line(hud::art_tooltip(texts, 1055, 10, 0.0f), "Level: 10  Regeneration: 36s  Damage: +350%"),
          "1055 auf Stufe 10: 36 s, Faktor 4,5 als +350 %");
    check(find_line(hud::art_tooltip(texts, 1055, 1, 12.4f), "Bard Rapier Thrust").find("(13s)") != std::string::npos,
          "läuft die Wartezeit, steht die verbleibende Zeit hinter dem Namen");

    const std::vector<hud::TipLine> song = hud::art_tooltip(texts, 68, 1, 0.0f);
    check(has_line(song, "Level: 1  Regeneration: 32s  Duration: 45s"),
          "68 auf Stufe 1: 20 + 12 s Wartezeit, Dauer 44 + 1 s (ohne UI_ART_DURATION das englische Wort)");
    TextTable german = texts_with_words({std::make_pair(TextTable::key_id("UI_ART_DURATION"), std::string("Dauer"))});
    check(has_line(hud::art_tooltip(german, 68, 1, 0.0f), "Level: 1  Regeneration: 32s  Dauer: 45s"),
          "UI_ART_DURATION benennt die Dauer (der Mod kann das Wort stellen)");
    check(!has_line(hud::art_tooltip(texts, 1055, 1, 0.0f), "Duration: 0s"),
          "eine Waffenkunst ohne Dauer zeigt keine Dauer");
}

// Zeilenumbruch: an Leerzeichen, an "\\n" aus dem Text des Mods, ein zu breites Wort bleibt ganz.
SACRED_TEST(hud_tip_wrap) {
    const std::vector<std::string> words = wrap_text("aaa bbb ccc", 7, chars);
    check(words == std::vector<std::string>({"aaa bbb", "ccc"}), "drei Wörter, sieben Pixel: zwei Zeilen");

    const std::vector<std::string> paragraphs = wrap_text("eins\n\nzwei drei", 0, chars);
    check(paragraphs == std::vector<std::string>({"eins", "", "zwei drei"}),
          "\"\\n\" beginnt eine neue Zeile, auch eine leere; ohne Breite wird sonst nicht umbrochen");

    const std::vector<std::string> long_word = wrap_text("kurz sehrlangeswort kurz", 6, chars);
    check(long_word.size() == 3 && long_word[1] == "sehrlangeswort",
          "ein Wort, das allein zu breit ist, behält seine Zeile und wird nicht zerschnitten");

    const std::vector<hud::TipLine> one = {{hud::skill_description(texts_with_words(), 2), 0xffb8b8b8u}};
    const std::vector<hud::TipLine> wrapped = hud::wrap_tip_lines(one, 30, chars);
    check(wrapped.size() > 1, "die lange Beschreibung von SKILL_DESC_2 wird zu mehreren Zeilen");
    bool fits = true, same_colour = true;
    for (const hud::TipLine& l : wrapped) {
        fits = fits && (l.text.size() <= 30 || l.text.find(' ') == std::string::npos);
        same_colour = same_colour && l.color == one[0].color;
    }
    check(fits, "keine umbrochene Zeile ist breiter als die Vorgabe (außer einem einzelnen zu breiten Wort)");
    check(same_colour, "alle Zeilen einer Beschreibung behalten ihre Farbe");
}
