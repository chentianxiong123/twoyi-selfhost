"""Read public SDK/QPR3 ext4 images with debugfs; print linker/APEX build metadata.

Images must be extracted from the pinned runtime33/framework33 archives using
their existing extraction offsets. No mount or reference-image input is used.
The printed image hashes allow comparison of a reproduction with the committed
profile/apex-metadata.json. This tool never writes to either image.
"""
import argparse
import hashlib
import io
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile

import framework33
import runtime33


def fields(raw):
    offset = 0

    def varint():
        nonlocal offset
        value = 0
        for shift in range(0, 70, 7):
            if offset >= len(raw):
                raise ValueError('truncated protobuf varint')
            byte = raw[offset]
            offset += 1
            value |= (byte & 127) << shift
            if byte < 128:
                return value
        raise ValueError('invalid protobuf varint')

    while offset < len(raw):
        tag = varint()
        field, wire = tag >> 3, tag & 7
        if not field:
            raise ValueError('invalid protobuf field number')
        if wire == 0:
            value = varint()
        elif wire == 2:
            size = varint()
            value = raw[offset:offset + size]
            offset += size
            if len(value) != size:
                raise ValueError('truncated protobuf field')
        else:
            raise ValueError('unexpected ApexManifest wire type')
        yield field, value


def collect(sdk, qpr3):
    sources = {}
    modules = {}
    with tempfile.TemporaryDirectory(prefix='public-apex-') as temp:
        work = Path(temp)
        for label, image, archive, sha in [
            ('qpr3', qpr3, framework33.ARCHIVE, framework33.SHA256),
            ('sdk33', sdk, runtime33.ARCHIVE, runtime33.SHA256),
        ]:
            # Check the public archive too: a caller cannot accidentally point
            # the extraction procedure at an unpinned SDK/GSI download.
            if runtime33.digest(runtime33.CACHE / archive) != sha:
                raise ValueError('public source archive checksum mismatch')
            sources[label] = dict(archive=archive, archive_sha256=sha,
                                  image_sha256=runtime33.digest(image))
            listing = subprocess.check_output(['/usr/sbin/debugfs', '-R',
                'ls -p /system/apex', image], text=True, stderr=subprocess.DEVNULL)
            for line in listing.splitlines():
                words = line.split('/')
                if len(words) < 7 or not words[5].endswith(('.apex', '.capex')):
                    continue
                bundle = words[5]
                if label == 'sdk33' and bundle not in (
                        'com.android.art.capex', 'com.android.appsearch.apex',
                        'com.android.runtime.apex', 'com.android.vndk.current.apex'):
                    continue
                target = work / bundle
                subprocess.run(['/usr/sbin/debugfs', '-R',
                    f'dump /system/apex/{bundle} {target}', image],
                    check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                with zipfile.ZipFile(target) as packed:
                    if bundle.endswith('.capex'):
                        with zipfile.ZipFile(io.BytesIO(packed.read('original_apex'))) as apex:
                            raw = apex.read('apex_manifest.pb')
                    else:
                        raw = packed.read('apex_manifest.pb')
                record = dict(source=label, bundle='/system/apex/' + bundle,
                              manifest_sha256=hashlib.sha256(raw).hexdigest(),
                              version_name='', provides=[], requires=[], jni=[])
                for tag, value in fields(raw):
                    if tag in (1, 5, 7, 8, 9):
                        value = value.decode()
                    if tag == 1:
                        name = value
                    elif tag == 2:
                        record['version'] = value
                    elif tag == 5:
                        record['version_name'] = value
                    elif tag in (7, 8, 9):
                        record[{7: 'provides', 8: 'requires', 9: 'jni'}[tag]].append(value)
                modules[name] = record
                if label == 'sdk33' and name == 'com.android.vndk.v33':
                    payload = work / 'vndk.img'
                    with zipfile.ZipFile(target) as packed:
                        with packed.open('apex_payload.img') as src, payload.open('wb') as dst:
                            shutil.copyfileobj(src, dst, 1024 * 1024)
                    target = work / 'llndk.txt'
                    subprocess.run(['/usr/sbin/debugfs', '-R',
                        f'dump /etc/llndk.libraries.33.txt {target}', payload],
                        check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                    llndk = sorted(line for line in target.read_text().splitlines()
                                   if line and not line.startswith('#'))
    return dict(sources=sources, llndk=llndk, modules=dict(sorted(modules.items())))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk-image', required=True, type=Path)
    parser.add_argument('--qpr3-image', required=True, type=Path)
    args = parser.parse_args()
    print(json.dumps(collect(args.sdk_image, args.qpr3_image), indent=2, sort_keys=True))
