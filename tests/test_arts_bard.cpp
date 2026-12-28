// Murkezz-Mod Aufgabe 3: die zwei Bard-Prototypen (Rapier 1055, Lute Song 68) aus engine/rules/art_tables.inc.
// Ohne Spieldaten laufen die Regeln; der Ablauf braucht sie und nutzt die Fixture wie die anderen Klassen
// (engine/game/arts.cpp: Hardhit und der allgemeine Zauber cast()).
#include "art_fixture.h"
#include "rules/runes.h"

// 1055/68 sind neue Datensätze in freien Lücken (1054/1057 beziehungsweise 67/69), belegt nur vom Mod-Text
// 60001/60002 aus mods/murkezz-mod/text/us.txt; das Klassenbit 0x2 (Bard id 2 aus docs/PROGRESS_2026-12-27.md,
// in dieser Engine der Gladiator als Stand-in) entscheidet, wer sie lernen kann.
SACRED_TEST(combat_arts_bard_tables) {
    const rules::WeaponArtRecord* rapier = rules::known_weapon_art(1055);
    check(rapier && rapier->name == 60001 && rapier->launch == rules::kLaunchEnemy && rapier->distance == 130 &&
              rapier->classes == 0x2 && rapier->flags == 1,
          "1055 Bard Rapier Thrust: Name 60001, aufs Ziel, Abstand 130, nur Klasse 2, nicht zu Pferd");
    check(rapier && rules::weapon_art_regeneration(*rapier, 1) == 9 &&
              rules::weapon_art_damage_factor(*rapier, 1) == 2.25f && rules::weapon_art_damage_factor(*rapier, 10) == 4.5f,
          "1055: 6 + 3 L Sekunden, Schadensfaktor 2,0 + 0,25 L");
    check(game::art_style(1055) == game::ArtStyle::Hardhit && rules::is_weapon_art(1055) &&
              rules::art_kind_for(1055, rules::kGladiator) == 2 && rules::art_kind_for(1055, rules::kSeraphim) == 0,
          "1055: Hardhit wie 1001, Waffenkunst der Klasse 2, nichts für die Seraphim");
    bool shortened = false;
    for (const int skill : rules::shortening_skills(1055)) shortened = shortened || skill == 25;
    check(shortened, "1055: Fertigkeit 25 kürzt wie die Nachbarwaffenkünste");

    const rules::SpellRecord* song = rules::known_spell(68);
    check(song && song->name == 60002 && song->launch == rules::kLaunchSelf && song->classes == 0x2,
          "68 Bard Lute Song: Name 60002, auf sich selbst, nur Klasse 2");
    check(song && rules::spell_regeneration(*song, 1) == 32 && rules::spell_value(*song, 0, 1) == 45 &&
              rules::spell_value(*song, 0, 100) == 120,
          "68: 20 + 12 L Sekunden, Dauer 44 + L bis 120");
    check(song && rules::spell_pair(*song, rules::kPairAttack, 1) == 15 &&
              rules::spell_pair(*song, rules::kPairDefense, 1) == 15 &&
              rules::spell_pair(*song, rules::kPairSpeed, 1) == 7,
          "68: A und D +15, Tempo +7 auf Stufe 1 (der allgemeine cast() macht daraus Anteile)");
    check(game::art_style(68) == game::ArtStyle::Spell && !rules::is_weapon_art(68) &&
              rules::art_kind_for(68, rules::kGladiator) == 1 && rules::art_kind_for(68, rules::kMage) == 0,
          "68: Zauber der Klasse 2, kein Eintrag in den anderen Klassen");
    check(game::art_name_text(1055) == 60001 && game::art_name_text(68) == 60002,
          "die Namen kommen aus den Texten 60001/60002 des Mods (mods/murkezz-mod/text/us.txt)");
    check(hud::hud_piece(hud::art_images(2, 1055).vivid) && hud::hud_piece(hud::art_images(1, 68).vivid),
          "1055 und 68 tragen vorhandene Bilder (die des Hardhit 1001 und des Zaubers 21)");
}

// Gladiator (Klasse 2) als Bard-Stand-in: -cheat-arts lernt beide, der Rapier schlägt zu, die Song hebt A und D.
SACRED_TEST_DATA(combat_arts_bard) {
    ArtFixture f(game_dir, 2);
    f.arts().learn_all();
    check(game::find_art(f.ch(), 1055) && game::find_art(f.ch(), 68), "beide Bard-Prototypen gelernt (Stufe 1)");

    const float attack = f.ch().block().attack, defense = f.ch().block().defense;
    check(started(f.make(68, 0)) && f.arts().effect_left(68) > 30,
          "68: die Lute Song läuft auf sich, Wirkung " + num(f.arts().effect_left(68)) + " s");
    check(f.ch().block().attack > attack && f.ch().block().defense > defense,
          "68: A " + num(attack) + " -> " + num(f.ch().block().attack) + ", D " + num(defense) + " -> " +
              num(f.ch().block().defense));
    check(f.make(68, 0) == game::ArtOrder::Locked, "68: gesperrt, solange die Song hält");

    f.arts().reset();
    f.home();
    f.clear();
    const uint32_t gob = f.goblin(2);
    check(gob != 0, "ein Goblin");
    int struck = 0, hurt = 0;
    for (int k = 0; k < 3; ++k) {  // der Trefferwurf darf danebenliegen, der Stich selbst zählt
        f.home();
        if (started(f.make(1055, gob))) struck += f.arts().strikes() >= 1 ? 1 : 0;
        hurt += f.lost(gob) > 0 ? 1 : 0;
    }
    check(struck >= 1 && hurt >= 1, "1055: Rapierstich schlägt zu und verletzt (" + std::to_string(struck) +
                                        " Treffer, " + std::to_string(f.lost(gob)) + " Schaden)");
    check(f.remaining(1055) > 0, "1055: die Regeneration läuft");
}
