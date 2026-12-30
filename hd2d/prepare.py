# Makes zelda3_assets.dat from the player's own ROM:  python3 hd2d/prepare.py <ROM>
# With a ROM in another language it makes zelda3_language_<code>.dat instead, the texts of the game.
# Called by the game at its first start. Nothing leaves this computer.
import hashlib, os, shutil, subprocess, sys, tempfile
import ctypes.wintypes  # PyInstaller does not scan the asset modules bundled as data.

def is_usa(rom):
    with open(rom, 'rb') as f:
        data = f.read(0x400201)
    return len(data) <= 0x400200 and hashlib.sha1(data[0x200:] if len(data) & 0xfffff == 0x200 else data).hexdigest() == '6d4f10a8b10e10dbe624cb23cf03b88bb8252973'

def run_language(folder, rom, target):
    sys.path.insert(0, os.path.join(folder, 'assets'))
    import runpy
    sys.argv = [os.path.join(folder, 'assets', 'extract_language.py'), rom, target]
    runpy.run_path(sys.argv[0], run_name='__main__')

def run(folder, rom):
    tool = os.path.join(folder, 'assets', 'restool.py')
    sys.path.insert(0, os.path.dirname(tool))
    for name in ('sprites', 'img', 'overworld', 'dungeon', 'sound'):
        os.makedirs(os.path.join(folder, 'assets', name), exist_ok=True)
    sys.argv = [tool, '--extract-from-rom', '-r', rom]
    import runpy
    runpy.run_path(tool, run_name='__main__')

def main():
    if len(sys.argv) != 2:
        sys.exit('usage: prepare.py <ROM>')
    rom = os.path.abspath(sys.argv[1])
    frozen = getattr(sys, 'frozen', False)
    folder = os.path.dirname(os.path.dirname(os.path.abspath(sys.executable if frozen else __file__)))
    try:
        import PIL, yaml
    except ImportError:
        if frozen:
            raise
        # Two small libraries are missing. They go into a folder of their own, the Python of the system stays as it is.
        env = os.path.join(folder, '.venv')
        python = os.path.join(env, 'Scripts', 'python.exe') if os.name == 'nt' else os.path.join(env, 'bin', 'python')
        if os.path.realpath(sys.prefix) == os.path.realpath(env):
            sys.exit('Pillow and PyYAML could not be installed.')
        if not os.path.exists(python):
            print('Preparing Python ...', flush=True)
            subprocess.check_call([sys.executable, '-m', 'venv', env])
        if subprocess.call([python, '-c', 'import PIL, yaml'], stderr=subprocess.DEVNULL):
            print('Loading Pillow and PyYAML ...', flush=True)
            subprocess.check_call([python, '-m', 'pip', 'install', '--disable-pip-version-check', '-r', os.path.join(folder, 'requirements.txt')])
        sys.exit(subprocess.call([python, os.path.abspath(__file__), rom]))
    if frozen:  # the finished program carries the tools in it. What they leave behind is not needed afterwards.
        target = os.path.join(os.getcwd(), 'zelda3_assets.dat')
        with tempfile.TemporaryDirectory(dir=os.path.dirname(target), ignore_cleanup_errors=True) as work:
            for name in ('assets', 'other'):
                shutil.copytree(os.path.join(sys._MEIPASS, name), os.path.join(work, name))
            if is_usa(rom):
                run(work, rom)
                os.chdir(os.path.dirname(target))
                from util import replace_staged_file
                replace_staged_file(os.path.join(work, 'zelda3_assets.dat'), target)
            else:
                run_language(work, rom, os.path.dirname(target))
                os.chdir(os.path.dirname(target))
    elif not is_usa(rom):
        run_language(folder, rom, os.getcwd())
    else:
        run(folder, rom)
    print('done')

main()
