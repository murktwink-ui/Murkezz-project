# Murkezz-Mod

Тестовый каркас (scaffold) мода «Осколочный Край» для движка re-sacredgold.
Сейчас содержит только один заметный текстовый патч, чтобы проверить, что
загрузка через `-mods` работает. Место под будущие замены моделей/анимаций
уже описано ниже.

## Структура

```
mods/
├── load_order.txt          # активирует этот мод (строка: murkezz-mod)
└── murkezz-mod/
    ├── mod.ini             # описание мода (name, version, author, ...)
    ├── README.md           # этот файл
    └── text/
        └── us.txt          # текстовый патч (заголовок кампании в меню)
```

Активация — строка `murkezz-mod` в `mods/load_order.txt`
(рядом с `sacred.exe` или в папке, заданной ключом `-mods`).

## Точные форматы 3D-моделей, скелетов и анимаций (проверено по коду)

Проверено в `engine/mods/mod_set.cpp` (`scan_mod`) и `engine/model/*`:

1. **Единственный путь замены через моды — папка `models/` с файлами `.grn`.**
   В `scan_mod` обрабатываются только `top == "models"` и расширение
   `ext == "grn"`; всё остальное (не-GRN) пропускается с записью в лог.
   Отдельных папок `skeleton/` или `animation/` для модов **нет**.

2. **Скелет и анимации — это НЕ отдельные файлы.** И модель, и скелет, и
   анимации упакованы в один Granny-1.2b-контейнер `.GRN` (в моде — `.grn`).
   Внутри одного файла (см. `engine/model/grn.h`):
   - скелет: секция `kGrnSkeletonSection`/`kGrnSkeleton`/`kGrnBoneList`/`kGrnBone`;
   - меши: `kGrnMeshSection`/`kGrnMesh`/`kGrnVertex*`/`kGrnTriangles`;
   - анимации: `kGrnAnimationSection`/`kGrnAnimation`/`kGrnTrackList`/`kGrnTrack`
     с кривыми на канал (`GrnCurve`: hold / linear / квадратичный B-сплайн).

3. **И модель, и анимация — это один и тот же тип файла `.GRN`.**
   В архиве `PAK/models.pak` (MDL v3) и `models03.pak` (см. `engine/model/mdl.h`):
   - записи-модели имеют флаг каталога `0x40`;
   - записи-движения (анимации) — флаг `0x41`;
   - каждая запись = описание (`ModelDesc`/`MotionDesc`) + сразу полный Granny-1.2b-файл.
   Мод-файл `models/<ИМЯ>.grn` заменяет Granny-данные записи **с тем же именем**
   (будь то модель или движение). Имя, слоты движений и собственный масштаб
   модели берутся из архива, а не из файла мода (`ModelPak::read_grn`).

4. **Как движок ищет замену:** `ModSet::model(entry_name)` берёт имя записи
   архива, отрезает суффикс `.GRN` (если есть) и сравнивает в верхнем регистре
   со стволом файла мода. То есть `murkezz-mod/models/FOO.grn` заменяет
   запись `FOO.GRN` (и модель, и движение) в `models.pak`/`models03.pak`.

**Итог:** через `mods/` 3D-модели, скелеты и анимации заменяются ТОЛЬКО файлами
`models/<ИМЯ>.grn` (Granny 1.2b). Скелет и анимации внутри этого же файла —
отдельного формата/папки для них нет.

## Как проверить загрузку через -mods

**Важно:** без `-original` (оригинальный режим моды не грузит вообще —
ни с `-mods`, ни без; в логе будет `Mods: aus im Original-Modus`).

```bat
:: mods/ рядом с sacred.exe — ключ -mods можно опустить:
sacred.exe -preview menu

:: или папка mods в другом месте:
sacred.exe -mods <путь-к-папке-mods> -preview menu
```

В `sacred.log` рядом с exe должно появиться (формат — из
`engine/mods/mod_set.cpp`, `load_mods`/`scan_mod`):

```
Mods: 1 aktiv (...\load_order.txt), Engine 0.16
  1. Murkezz-Mod 0.1 von Murkezz [murkezz-mod]: ...
Mod-Inhalt: 1 Mods: 0 Texturen, 0 Modelle, 0 Töne, 1 Texte, 0 Tabellenzeilen, 0 Skriptdateien, 0 Dateien
Mods: 1 Texte für "us" gesetzt (0 neu)
```

Визуально: в главном меню заголовок кампании вместо `Ancaria Campaign`
станет `Oskolochny Krai — Murkezz test` (ключ
`UI_MAINMENU_CAMPAIGN_SACRED` в `text/us.txt`).
