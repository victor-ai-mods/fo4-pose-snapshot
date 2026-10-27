# Pose Snapshot

Снимок позы из Fallout 4 (1.10.163) в Blender: по клавише **F10** в игре F4SE-плагин записывает мировые
матрицы всех узлов игрока и актёров в радиусе 1000 единиц, а `tools\snapshot_blend.py` строит из снимка сцену
Blender — каждая надетая часть собирается из своего NIF так же, как её рисует игра.

## Что пишет плагин

`<Мои документы>\My Games\Fallout4\F4SE\PoseSnapshot\snap_<дата>_<время>.json`:

- `camera` — матрица камеры игры и её frustum;
- на актёра: `nodes` — все узлы его 3D (имя, тип, родитель, флаги, local и world: строки поворота 3×3,
  смещение, масштаб), `geometry` — формы и кости, которыми игра их деформирует (из `BSSkin::Instance`: массив
  костей в `+0x10`, число в `+0x20`, проверено по `BSSkin::Instance::LinkObject`), `parts` — надетые части
  (`BipedAnim`, `Actor + 0x428`): ARMO, ARMA, файл модели, корень 3D.

Клавиша меняется в `Data\F4SE\Plugins\PoseSnapshot.ini`: `Key=0x79` (код виртуальной клавиши).
В игре после снимка — сообщение «Снимок позы: …».

## Сцена в Blender

    python tools\snapshot_blend.py [snap.json] [--no-open] [--preview]

или двойной щелчок по `Открыть последний снимок.bat` (берёт последний снимок). Рядом со снимком появляется
`.blend` и открывается в Blender.

- Вершина = Σ вес × (мировая матрица кости из снимка @ skin → bone из NIF) @ вершина — как у игры.
- NIF: сначала свободные файлы в `Data\Meshes`, потом архивы `*.ba2`; голова — FaceGen
  (`FaceGenData\FaceGeom\<плагин>\<id>.nif`).
- Коллекции: на актёра, внутри — по части (имя NIF), «Голова», «Ткань» (капсулы физики на своих костях; если
  надет отладочный предмет пальто — шарики, связи, поводки), «Узлы скелета» (все узлы — пустышки со
  своими осями и именами, коллекция спрятана).
- Камера — игровая (вид из неё включён); начало координат — у главного актёра (первого рядом с игроком).

Нужны: Blender 5.2, `..\fo4-ncr-mercs\tools` (nif_read, ba2, run_limited), `..\fo4-winter-coats\tools`
(hkx_cloth, cloth_debug, run_blender).

## Сборка и установка

    python tools/build.py      # Release-DLL (VS 18, CMake, CommonLibF4 из ..\fo4-nearest-quest-tracker)
    python tools/deploy.py     # в D:\Games\Fallout 4\Data\F4SE\Plugins (игра должна быть закрыта)
