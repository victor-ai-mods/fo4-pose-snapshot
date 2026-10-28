"""
Раскладка плагина снимков в основную игру (только при закрытой игре: DLL занята, пока игра работает).

    python tools/deploy.py           — PoseSnapshot.dll в Data\\F4SE\\Plugins
    python tools/deploy.py --remove  — убрать DLL

Рядом кладётся PoseSnapshot.ini (клавиши, серия; прежний — в Backup).
Снимки: <Мои документы>\\My Games\\Fallout4\\F4SE\\PoseSnapshot\\snap_*.json (клавиша F12 в игре), серии F10 —
в PoseSnapshot\\series_<время>\\.
Перезаписываемая старая DLL сначала уезжает в <игра>\\Backup.
"""

import argparse
import datetime
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = os.environ.get('FO4_PATH', r'D:\Games\Fallout 4')
DLL = 'PoseSnapshot.dll'
INI = 'PoseSnapshot.ini'
TARGET = os.path.join(GAME, 'Data', 'F4SE', 'Plugins', DLL)
SCRIPTS = os.path.join(GAME, 'Data', 'Scripts')


def game_running():
    """this game folder's Fallout4.exe is running (other copies - Dev, AE, NG benches - do not hold its DLL)"""
    out = subprocess.run(['powershell', '-NoProfile', '-Command',
                          '(Get-Process Fallout4 -ErrorAction SilentlyContinue).Path'],
                         capture_output=True, text=True).stdout
    exe = os.path.normcase(os.path.join(GAME, 'Fallout4.exe'))
    return any(os.path.normcase(line.strip()) == exe for line in out.splitlines())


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
    scripts = os.path.join(ROOT, 'build', 'scripts')
    pex = sorted(f for f in os.listdir(scripts) if f.lower().endswith('.pex')) if os.path.isdir(scripts) else []
    if args.remove:
        for path in [TARGET] + [os.path.join(SCRIPTS, f) for f in pex]:
            if os.path.exists(path):
                backup(path)
                os.remove(path)
                print('убрано:', path)
        return
    source = os.path.join(ROOT, 'build', 'vs', 'Release', DLL)
    if not os.path.exists(source):
        sys.exit('нет %s — сначала python tools/build.py' % source)
    backup(TARGET)
    shutil.copy2(source, TARGET)
    print('положено:', TARGET)
    ini = os.path.join(os.path.dirname(TARGET), INI)
    if os.path.exists(ini):
        backup(ini)
    shutil.copy2(os.path.join(ROOT, INI), ini)
    print('положено:', ini)
    if not pex:
        sys.exit('нет скриптов обхода поз в %s — сначала python tools/build.py' % scripts)
    for f in pex:                                   # the pose tour (F10)
        shutil.copy2(os.path.join(scripts, f), os.path.join(SCRIPTS, f))
        print('положено:', os.path.join(SCRIPTS, f))


if __name__ == '__main__':
    main()
