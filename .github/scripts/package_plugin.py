import argparse
import hashlib
import io
import json
import os
from pathlib import Path, PurePosixPath
import shlex
import shutil
import subprocess
import tarfile
import tempfile


ROOT = Path(__file__).resolve().parents[2]


def run(command):
    return subprocess.check_output([str(part) for part in command])


def package(args):
    manifest = json.loads((ROOT / 'plugin.json').read_text())
    if manifest['slug'] != 'TC-Found-Sound':
        raise ValueError('Unexpected plugin slug')
    binary_name = 'plugin.dylib' if args.platform.startswith('mac-') else 'plugin.dll' if args.platform == 'win-x64' else 'plugin.so'
    binary = ROOT / args.binary
    if binary.name != binary_name:
        raise ValueError('Binary does not match target platform')
    destination = ROOT / 'dist' / manifest['slug']
    if destination.exists():
        shutil.rmtree(destination)
    destination.mkdir(parents=True)
    staged = destination / binary.name
    shutil.copyfile(binary, staged)
    if args.platform.startswith('mac-'):
        nm = shlex.split(os.environ.get('NM', 'nm'))
        codesign = shlex.split(os.environ.get('CODESIGN', 'codesign -f -s -'))
        if not nm or not codesign:
            raise ValueError('NM and CODESIGN must specify non-empty commands')
        exported = run([*nm, '-gj', staged]).decode().splitlines()
        run([*shlex.split(args.strip), '-S', '-x', staged])
        if sorted(exported) != sorted(run([*nm, '-gj', staged]).decode().splitlines()):
            raise ValueError('Stripping changed exported symbols')
        if 'non-external' in run([*nm, '-m', staged]).decode():
            raise ValueError('Stripped binary retains local symbols')
        run([*shlex.split(args.install_name_tool), '-change', 'libRack.dylib', '/tmp/Rack2/libRack.dylib', staged])
        run([*codesign, staged])
        run(['codesign', '--verify', '--strict', staged])
        linkage = run([*shlex.split(args.otool), '-L', staged]).decode()
        if '/tmp/Rack2/libRack.dylib' not in linkage or '/Users/' in '\n'.join(linkage.splitlines()[1:]):
            raise ValueError('Incorrect Rack linkage')
    else:
        run([*shlex.split(args.strip), '-s', staged])
    shutil.copyfile(ROOT / 'plugin.json', destination / 'plugin.json')
    notices = sorted(path for path in ROOT.glob('LICENSE*') if path.is_file())
    for path in notices:
        shutil.copyfile(path, destination / path.name)
    shutil.copytree(ROOT / 'res', destination / 'res', symlinks=True,
                    ignore=shutil.ignore_patterns('.DS_Store', '._*', '__MACOSX'))
    files = {path.relative_to(destination).as_posix(): path for path in destination.rglob('*') if path.is_file()}
    if any(path.is_symlink() for path in destination.rglob('*')):
        raise ValueError('Symlinks are not distributable')
    if sum(path.stat().st_size for path in files.values()) > 4 * 1024 * 1024:
        raise ValueError('Stripped distribution exceeds 4 MiB unpacked')
    expected = {name: hashlib.sha256(path.read_bytes()).digest() for name, path in files.items()}
    output = ROOT / 'dist' / f'{manifest["slug"]}-{manifest["version"]}-{args.platform}.vcvplugin'
    with tempfile.TemporaryDirectory(dir=output.parent) as temporary:
        raw = Path(temporary) / 'archive.tar'
        with tarfile.open(raw, 'w', format=tarfile.PAX_FORMAT) as archive:
            for name, source in sorted(files.items()):
                data = source.read_bytes()
                info = tarfile.TarInfo(manifest['slug'] + '/' + name)
                info.size = len(data)
                info.mode = 0o755 if name == binary_name else 0o644
                info.mtime = 0
                archive.addfile(info, io.BytesIO(data))
        run(['zstd', '-19', '-q', '-f', raw, '-o', output])
        run(['zstd', '-t', output])
        run(['zstd', '-d', '-q', '-f', output, '-o', raw])
        actual = {}
        with tarfile.open(raw) as archive:
            for member in archive:
                name = PurePosixPath(member.name)
                if (name.is_absolute() or '..' in name.parts or name.parts[0] != manifest['slug']
                        or not member.isfile() or any(part.startswith('.') for part in name.parts)):
                    raise ValueError('Unexpected archive entry: ' + member.name)
                relative = '/'.join(name.parts[1:])
                if relative in actual:
                    raise ValueError('Duplicate archive entry: ' + relative)
                actual[relative] = hashlib.sha256(archive.extractfile(member).read()).digest()
        if actual != expected:
            raise ValueError('Archive differs from staged distribution')
    for path in notices:
        if expected[path.name] != hashlib.sha256(path.read_bytes()).digest():
            raise ValueError('Packaged notice differs: ' + path.name)
    print('Package ready: ' + str(output), flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--binary', required=True)
    parser.add_argument('--platform', required=True, choices=('mac-x64', 'mac-arm64', 'win-x64', 'lin-x64'))
    parser.add_argument('--strip', default='strip')
    parser.add_argument('--install-name-tool', default='install_name_tool')
    parser.add_argument('--otool', default='otool')
    package(parser.parse_args())
