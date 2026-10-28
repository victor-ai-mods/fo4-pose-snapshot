"""
Сборка Release-DLL (CMake из VS 18): build/vs/Release/PoseSnapshot.dll, и скрипты обхода поз
scripts/*.psc -> build/scripts/*.pex (PapyrusCompiler игры).

    python tools/build.py

Тяжёлая сборка при запущенной игре — через ограничитель:
    python -I ..\\fo4-ncr-mercs\\tools\\run_limited.py --mem 4 --cpu 50 -- python -I tools\\build.py
"""

import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VS = r'C:\Program Files\Microsoft Visual Studio\18\Enterprise'
CMAKE = os.path.join(VS, r'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe')
VCPKG = os.path.join(VS, r'VC\vcpkg')
PAPYRUS = r'D:\Games\Fallout 4\Papyrus Compiler\PapyrusCompiler.exe'
BASE_SOURCES = r'D:\Games\Fallout 4\Data\Scripts\Source\Base'


def run(args):
    print('>', ' '.join(os.path.basename(a) if i == 0 else a for i, a in enumerate(args)))
    result = subprocess.run(args, cwd=ROOT, env=dict(os.environ, VCPKG_ROOT=VCPKG))
    if result.returncode:
        sys.exit('ошибка: код %d' % result.returncode)


def scripts():
    """scripts\\*.psc -> build\\scripts\\*.pex (the pose tour; the official compiler, vanilla sources for imports)"""
    out = os.path.join(ROOT, 'build', 'scripts')
    os.makedirs(out, exist_ok=True)
    run([PAPYRUS, os.path.join(ROOT, 'scripts'), '-i=%s;%s' % (os.path.join(ROOT, 'scripts'), BASE_SOURCES),
         '-o=' + out, '-f=Institute_Papyrus_Flags.flg', '-all'])
    print('скрипты:', ', '.join(sorted(os.listdir(out))))


def main():
    run([CMAKE, '--preset', 'vs'])
    run([CMAKE, '--build', '--preset', 'release'])
    print('готово:', os.path.join(ROOT, 'build', 'vs', 'Release', 'PoseSnapshot.dll'))
    scripts()
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import build_esp                                # PoseSnapshot.esp: the pose tour's quest and AI packages
    build_esp.main()


if __name__ == '__main__':
    main()
