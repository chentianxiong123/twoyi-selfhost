#!/usr/bin/env python3
"""Read selected ZIP members from the official Twoyi APK using HTTP Range only.

This never downloads or saves the whole APK. It keeps extracted members in memory and
creates a temporary, manifest-only ZIP for local aapt2 parsing, then removes it.
"""

from __future__ import annotations

import hashlib
import os
import shutil
import subprocess
import tempfile
import urllib.request
import zipfile

URL = "https://dl.twoyi.ai/twoyi_0.7.5-11131322.apk"
MAX_RANGE_BYTES = 12_000_000
HEADERS = {"User-Agent": "Mozilla/5.0", "Accept-Encoding": "identity"}
PREVIOUS_SHA256 = {
    "classes.dex": "05fde6b0abe42b5841cacecb6dccd01bf9496c82a7198a34bc4246b941757b3d",
    "lib/arm64-v8a/libloader.so": (
        "666044832d2e925d771b89da26231fa05a3a9c88362dd311705862f585be1106"
    ),
    "lib/arm64-v8a/libtwoyi.so": (
        "5169a972d6741ace5a9445bde5b3fb4c2f8c06cc4fb1c0cada9f46371c349c72"
    ),
}


class HttpRangeFile:
    def __init__(self, url: str) -> None:
        request = urllib.request.Request(url, method="HEAD", headers=HEADERS)
        with urllib.request.urlopen(request, timeout=20) as response:
            self.length = int(response.headers["Content-Length"])
            self.last_modified = response.headers.get("Last-Modified", "unknown")
        self.url = url
        self.position = 0
        self.bytes_read = 0

    def seekable(self) -> bool:
        return True

    def readable(self) -> bool:
        return True

    def tell(self) -> int:
        return self.position

    def seek(self, offset: int, whence: int = 0) -> int:
        if whence == 0:
            self.position = offset
        elif whence == 1:
            self.position += offset
        elif whence == 2:
            self.position = self.length + offset
        else:
            raise ValueError(f"invalid whence: {whence}")
        return self.position

    def read(self, size: int = -1) -> bytes:
        if size is None or size < 0:
            size = self.length - self.position
        size = min(size, self.length - self.position)
        if size <= 0:
            return b""
        if self.bytes_read + size > MAX_RANGE_BYTES:
            raise RuntimeError(
                f"HTTP Range byte cap exceeded: {self.bytes_read + size} > "
                f"{MAX_RANGE_BYTES}"
            )

        start = self.position
        end = start + size - 1
        request = urllib.request.Request(
            self.url,
            headers={**HEADERS, "Range": f"bytes={start}-{end}"},
        )
        with urllib.request.urlopen(request, timeout=30) as response:
            if response.status != 206:
                raise RuntimeError(
                    f"server did not honor Range (HTTP {response.status}); body not read"
                )
            expected_prefix = f"bytes {start}-{end}/"
            if not response.headers.get("Content-Range", "").startswith(
                expected_prefix
            ):
                raise RuntimeError(
                    f"unexpected Content-Range: {response.headers.get('Content-Range')}"
                )
            data = response.read(size + 1)
        if len(data) != size:
            raise RuntimeError(f"short Range response: {len(data)} != {size}")

        self.position += size
        self.bytes_read += size
        return data


def main() -> int:
    remote = HttpRangeFile(URL)
    with zipfile.ZipFile(remote) as apk:
        manifest = apk.read("AndroidManifest.xml")
        results: list[tuple[str, str, str]] = []
        for member, expected in PREVIOUS_SHA256.items():
            data = apk.read(member)
            actual = hashlib.sha256(data).hexdigest()
            results.append((member, actual, "MATCH" if actual == expected else "DIFF"))

    print(f"APK bytes: {remote.length}")
    print(f"Last-Modified: {remote.last_modified}")
    print(f"HTTP Range bytes read: {remote.bytes_read}")
    print(f"AndroidManifest.xml bytes: {len(manifest)}")
    for member, actual, comparison in results:
        print(f"{comparison} {member} sha256={actual}")

    aapt2 = shutil.which("aapt2")
    if aapt2 is None:
        raise RuntimeError("aapt2 is required to decode AndroidManifest.xml")
    temp_path: str | None = None
    try:
        with tempfile.NamedTemporaryFile(
            prefix="twoyi-manifest-only-", suffix=".apk", delete=False
        ) as temp:
            temp_path = temp.name
        with zipfile.ZipFile(temp_path, "w", compression=zipfile.ZIP_STORED) as mini_apk:
            mini_apk.writestr("AndroidManifest.xml", manifest)
        parsed = subprocess.run(
            [aapt2, "dump", "xmltree", "--file", "AndroidManifest.xml", temp_path],
            check=True,
            capture_output=True,
            text=True,
            timeout=15,
        )
        print("Manifest identity and SDK fields:")
        for line in parsed.stdout.splitlines():
            if any(
                key in line
                for key in (
                    "versionCode",
                    "versionName",
                    "package=",
                    "minSdkVersion",
                    "targetSdkVersion",
                )
            ):
                print(line.strip())
    finally:
        if temp_path and os.path.exists(temp_path):
            os.unlink(temp_path)

    return 0 if all(result == "MATCH" for _, _, result in results) else 2


if __name__ == "__main__":
    raise SystemExit(main())
