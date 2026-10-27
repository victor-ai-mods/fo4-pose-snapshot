"""
Раскладка плагина снимков в основную игру (только при закрытой игре: DLL занята, пока игра работает).

    python tools/deploy.py           — PoseSnapshot.dll в Data\\F4SE\\Plugins
    python tools/deploy.py --remove  — убрать DLL

Снимки: <Мои документы>\\My Games\\Fallout4\\F4SE\\PoseSnapshot\\snap_*.json (клавиша F10 в игре).
Перезаписываемая старая DLL сначала уезжает в <игра>\\Backup.
"""

import argparse
import datetime
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = os.environ.get('FO4_PATH', r'D:\Games\Fallout 4')
DLL = 'PoseSnapshot.dll'
TARGET = os.path.join(GAME, 'Data', 'F4SE', 'Plugins', DLL)


def game_running():
    out = os.popen('tasklist /FI "IMAGENAME eq Fallout4.exe" /NH').read()
    return 'fallout4.exe' in out.lower()


def backup(path):
    if not os.path.exists(path):
        return
    stamp = datetime.datetime.now().strftime('%Y%m%d-%H%M%S')
    target_dir = os.path.join(GAME, 'Backup')
    os.makedirs(target_dir, exist_ok=True)
    shutil.copy2(path, os.path.join(target_dir, '%s.%s.bak' % (os.path.basename(path), stamp)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--remove', action='store_true')
    args = ap.parse_args()
    if game_running():
        sys.exit('игра запущена — сначала закройте её')
    if args.remove:
        if os.path.exists(TARGET):
            backup(TARGET)
            os.remove(TARGET)
        print('убрано:', TARGET)
        return
    source = os.path.join(ROOT, 'build', 'vs', 'Release', DLL)
    if not os.path.exists(source):
        sys.exit('нет %s — сначала python tools/build.py' % source)
    backup(TARGET)
    shutil.copy2(source, TARGET)
    print('положено:', TARGET)


if __name__ == '__main__':
    main()
