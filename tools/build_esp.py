"""
PoseSnapshot.esp (ESL, только для разработки): квест обхода поз с пакетами ИИ.

    python tools/build_esp.py      -> build/PoseSnapshot.esp

Зачем: напарница не слушается PathToReference / StartSneaking из скрипта — её пакет «следовать за игроком» (алиас
Companion квеста Followers, приоритет 90) сразу перебивает их (2026-10-28: Кейт стояла, присела на миг и встала).
Пакеты на алиасе квеста с бо́льшим приоритетом идут раньше — так моды обычно и водят NPC.

Квест PST_TourQuest (приоритет 100, не стартует сам; скрипт PoseSnapshotTour.psc: Start / Stop) и алиасы:
  0 Target    — точка, к которой идти (маркер, ForceRefTo)
  1 Walk      — идёт к Target            (Travel, шагом)
  2 Run       — бежит к Target           (Travel, бегом)
  3 SneakWalk — идёт крадучись к Target  (Travel, шагом, всегда красться)
  4 SneakHold — крадётся на месте у Target (HoldPosition, всегда красться)
Пакеты — копии устройства ванильных экземпляров шаблонов Travel (00002CB0; образец DmndIntroWellinghamTraveltoMalcolm
001BEE46: Location + 3 Bool, UNAM 1 3 5 7, XNAM 8) и HoldPosition (0001D415; образец
RESceneLC01Accused_HoldPositionCombat 00237B2A: Location, UNAM 0, XNAM 1); цель — алиас квеста (PLDT тип 8).
Поля по wbDefinitionsFO4.pas (xEdit).
"""
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, '..', 'fo4-ncr-mercs', 'tools'))
from esp_writer import TES4_LIGHT, Record, build_plugin, zstring  # noqa: E402

OUT = os.path.join(ROOT, 'build', 'PoseSnapshot.esp')
MASTERS = ['Fallout4.esm']
OWN = len(MASTERS) << 24
QUEST = OWN | 0x800
TRAVEL, HOLD_POSITION = 0x00002CB0, 0x0001D415          # шаблоны пакетов в Fallout4.esm
PRIORITY = 100                                          # выше Followers (90) и COMCait (70)

# PKDT general flags
PREFERRED_SPEED, ALWAYS_SNEAK, IGNORE_COMBAT = 0x2000, 0x20000, 0x100000
WALK, RUN = 0, 2                                        # Preferred Speed: Walk, Jog, Run, Fast Walk
ARRIVE = 40                                             # радиус прибытия у цели
# алиасы: Optional | Allow Reuse in Quest | Allow Reserved (напарница занята квестами спутников)
ALIAS_FLAGS = 0x2 | 0x8 | 0x200

# (FormID, EditorID, алиас, шаблон, скорость, флаги)
PACKAGES = [
    (OWN | 0x801, 'PST_Walk', 'Walk', TRAVEL, WALK, PREFERRED_SPEED | IGNORE_COMBAT),
    (OWN | 0x802, 'PST_Run', 'Run', TRAVEL, RUN, PREFERRED_SPEED | IGNORE_COMBAT),
    (OWN | 0x803, 'PST_SneakWalk', 'SneakWalk', TRAVEL, WALK, PREFERRED_SPEED | IGNORE_COMBAT | ALWAYS_SNEAK),
    (OWN | 0x804, 'PST_SneakHold', 'SneakHold', HOLD_POSITION, WALK, IGNORE_COMBAT | ALWAYS_SNEAK),
]


def package(fid, edid, template, speed, flags):
    p = Record(b'PACK', fid, edid)
    p.add(b'PKDT', struct.pack('<IBBBBHH', flags, 0x12, 0, speed, 0, 0, 0))     # тип 18 = Package
    # расписание: всегда. Месяц 0 = любой: загрузчик (TESPackage::ClearData) прибавляет 1 к месяцу только у записей
    # версии < 122, поэтому -1 «любой» лишь в старых записях; у нас (версия 131) -1 остаётся -1, проверка месяца в
    # QualifyAsCurrentPackage не проходит и пакет не выбирается никогда (2026-10-28: Кейт не двигалась)
    p.add(b'PSDT', bytes.fromhex('00ff00ffff00000000000000'))
    p.add(b'QNAM', struct.pack('<I', QUEST))
    location = struct.pack('<iiiI', 8, 0, ARRIVE, 0)                          # алиас 0 (Target)
    if template == TRAVEL:
        p.add(b'PKCU', struct.pack('<III', 4, TRAVEL, 1))
        p.add(b'ANAM', zstring('Location'))
        p.add(b'PLDT', location)
        for value in (0, 1, 0):                                                 # как у образца
            p.add(b'ANAM', zstring('Bool'))
            p.add(b'CNAM', bytes([value]))
        for index in (1, 3, 5, 7):
            p.add(b'UNAM', bytes([index]))
        p.add(b'XNAM', bytes([8]))
    else:
        p.add(b'PKCU', struct.pack('<III', 1, HOLD_POSITION, 1))
        p.add(b'ANAM', zstring('Location'))
        p.add(b'PLDT', location)
        p.add(b'UNAM', bytes([0]))
        p.add(b'XNAM', bytes([1]))
    for marker in (b'POBA', b'POEA', b'POCA'):                                  # OnBegin / OnEnd / OnChange: пусто
        p.add(marker, b'')
        p.add(b'INAM', struct.pack('<I', 0))
        p.add(b'PDTO', bytes(8))
    return p


def quest():
    q = Record(b'QUST', QUEST, 'PST_TourQuest')
    q.add(b'FULL', zstring('Pose tour'))
    q.add(b'DNAM', struct.pack('<HBBfI', 0, PRIORITY, 0, 0.0, 0))
    q.add(b'NEXT', b'')
    q.add(b'ANAM', struct.pack('<I', 1 + len(PACKAGES)))                        # следующий свободный номер алиаса
    aliases = [(0, 'Target', None)] + [(k + 1, alias, fid) for k, (fid, _e, alias, *_r) in enumerate(PACKAGES)]
    for index, name, pack in aliases:
        q.add(b'ALST', struct.pack('<I', index))
        q.add(b'ALID', zstring(name))
        q.add(b'FNAM', struct.pack('<I', 0x2 if pack is None else ALIAS_FLAGS))
        if pack is not None:
            q.add(b'ALPC', struct.pack('<I', pack))
        q.add(b'VTCK', struct.pack('<I', 0))
        q.add(b'ALED', b'')
    return q


def main():
    packs = [package(fid, edid, template, speed, flags) for fid, edid, _a, template, speed, flags in PACKAGES]
    data = build_plugin(MASTERS, [(b'QUST', [quest()]), (b'PACK', packs)], 0x805, flags=TES4_LIGHT)
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    open(OUT, 'wb').write(data)
    print('%s: квест %08X, пакеты %s, %d байт' % (OUT, QUEST, ', '.join(e for _f, e, *_r in PACKAGES), len(data)))


if __name__ == '__main__':
    main()
