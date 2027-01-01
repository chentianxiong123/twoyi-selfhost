"""Avoid uploading an unchanged private system archive during development."""
import hashlib


def stage_system(adb, host, archive):
    with archive.open('rb') as stream:
        hash_ = hashlib.sha256()
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            hash_.update(block)
        digest = hash_.hexdigest()
        current = adb('shell', f'run-as {host} sh -c "'
                      'if test -f files/local-system.zip; then sha256sum files/local-system.zip; fi"')
        if current.split()[:1] == [digest]:
            print('System archive unchanged; reused private ZIP (0 upload bytes)', flush=True)
            return False
        stream.seek(0)
        adb('shell', '-T', f'run-as {host} sh -c "umask 077 && mkdir -p files && '
            'cat > files/system.tmp && mv files/system.tmp files/local-system.zip"', stdin=stream)
    installed = adb('shell', f'run-as {host} sha256sum files/local-system.zip')
    if installed.split()[:1] != [digest]:
        raise RuntimeError('Private system archive differs after upload')
    print(f'System archive updated: {archive.stat().st_size} upload bytes', flush=True)
    return True
