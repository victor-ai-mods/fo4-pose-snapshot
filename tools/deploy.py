"""
Раскладка плагина снимков в основную игру (только при закрытой игре: DLL занята, пока игра работает).

    python tools/deploy.py           — PoseSnapshot.dll в Data\\F4SE\\Plugins
    python tools/deploy.py --remove  — убрать DLL

Рядом кладётся PoseSnapshot.ini (клавиши, серия; прежний — в Backup); скрипты обхода поз — в Data\\Scripts;
PoseSnapshot.esp (квест обхода с пакетами ИИ) — в Data и включается в обоих списках плагинов (живой в
%LOCALAPPDATA%\\Fallout4 и копия репака в папке игры) и loadorder.txt.
Снимки: <Мои документы>\\My Games\\Fallout4\\F4SE\\PoseSnapshot\\snap_*.json (клавиша F12 в игре), обход F10 —
в PoseSnapshot\\tour_<время>\\, серия Shift+F10 — в PoseSnapshot\\series_<время>\\.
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
ESP = 'PoseSnapshot.esp'
LISTS = [os.path.expandvars(r'%LOCALAPPDATA%\Fallout4\Plugins.txt'), os.path.join(GAME, 'fallout4', 'Plugins.txt')]
LOADORDER = os.path.expandvars(r'%LOCALAPPDATA%\Fallout4\loadorder.txt')


def add_line(path, line, backup):
    """the plugin's line at the end of a plugin list (once; the list backed up once a day first)"""
    raw = open(path, 'rb').read()
    nl = b'\r\n' if b'\r\n' in raw else b'\n'
    lines = raw.decode('utf-8').splitlines()
    if any(x.strip().lstrip('*').lower() == ESP.lower() for x in lines):
        return False
    if backup:
        bak = path + '.bak-posesnapshot-' + datetime.date.today().strftime('%Y%m%d')
        if not os.path.exists(bak):
            shutil.copy2(path, bak)
    lines.append(line)
    open(path, 'wb').write(nl.join(x.encode('utf-8') for x in lines) + nl)
    return True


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
    esp = os.path.join(ROOT, 'build', ESP)
    if not os.path.exists(esp):
        sys.exit('нет %s — сначала python tools/build_esp.py' % esp)
    shutil.copy2(esp, os.path.join(GAME, 'Data', ESP))
    print('положено:', os.path.join(GAME, 'Data', ESP))
    for path in LISTS:
        if os.path.exists(path):
            print(path, 'включён' if add_line(path, '*' + ESP, True) else 'уже включён')
    if os.path.exists(LOADORDER):
        print(LOADORDER, 'добавлен' if add_line(LOADORDER, ESP, False) else 'уже есть')


if __name__ == '__main__':
    main()
