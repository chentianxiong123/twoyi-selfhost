#!/usr/bin/env python3
"""A-0 offline reference implementation, derived from 0.7.5 dex.

Verifies the Java envelope and payload hashes; does NOT run Android/JNI USTAR
extraction. Lab signatures require a lab trust store; the official APK will
reject keys absent from its own trust store. No APK is modified by this tool.
"""
import argparse
import base64
import hashlib
import json
import pathlib
import re
import struct
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
MAX_DECODED = 3221225472


def require(condition, message):
    if not condition:
        raise ValueError(message)


def canonical(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":"),
                      ensure_ascii=True, allow_nan=False).encode("ascii")


def no_duplicates(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, "duplicate JSON key: " + key)
        result[key] = value
    return result


def decode_json(data, limit, is_canonical=True):
    require(0 < len(data) <= limit, "JSON size outside contract")
    value = json.loads(data.decode("ascii"), object_pairs_hook=no_duplicates)
    require(type(value) is dict, "JSON must be an object")
    if is_canonical:
        require(canonical(value) == data, "JSON is not canonical")
    return value


def keys(obj, expected):
    require(type(obj) is dict and set(obj) == set(expected.split()),
            "object keys mismatch: " + expected)


def matches(pattern, value):
    return type(value) is str and re.fullmatch(pattern, value, re.ASCII) is not None


def integer(value, label):
    require(type(value) is int and -(1 << 63) <= value < (1 << 63),
            label + " must be a signed 64-bit integer")
    return value


def validate_manifest(m, import_profile=True):
    version = integer(m.get("schemaVersion"), "schemaVersion")
    require(version in (1, 2), "ROM manifest schemaVersion mismatch")
    keys(m, "bomVersion channel loaderAbi romVersion rootfs schemaVersion target"
         + (" runtime" if version == 2 else ""))
    require(m["loaderAbi"] == "at-flags-v1", "ROM manifest schema/loader ABI mismatch")
    runtime = m.get("runtime", "direct")
    require(runtime in ("direct", "appzygote"), "ROM runtime is invalid")
    require(m["channel"] in ("debug", "release"), "ROM channel is invalid")
    require(matches(r"[A-Za-z0-9._+-]{1,255}", m["romVersion"]), "ROM version is invalid")
    if m["channel"] == "debug":
        require(m["bomVersion"] is None, "debug ROM must use bomVersion=null")
    else:
        require(matches(r"[A-Za-z0-9][A-Za-z0-9._+-]{0,127}", m["bomVersion"]),
                "release ROM bomVersion is invalid")
    root = m["rootfs"]
    keys(root, "artifacts decodedSha256 decodedSize type zstdFrameSha256")
    require(root["type"] == "ustar", "unsupported ROM rootfs type")
    size = integer(root["decodedSize"], "decodedSize")
    require(1 <= size <= MAX_DECODED, "ROM decoded size outside contract")
    for field in ("decodedSha256", "zstdFrameSha256"):
        require(matches(r"[0-9a-f]{64}", root[field]), field + " must be lowercase SHA-256 hex")
    artifacts = root["artifacts"]
    require(type(artifacts) is list, "ROM rootfs.artifacts must be an array")
    previous = ""
    for path in artifacts:
        require(matches(r"(?:system|vendor|product|system_ext|odm|oem)/[ -~]+.(?:odex|vdex|art|oat)", path)
                and len(path) <= 249 and path > previous,
                "ROM artifacts require sorted unique immutable paths")
        require(all(part not in ("", ".", "..") for part in path.split("/")),
                "ROM artifact path is not canonical")
        previous = path
    target = m["target"]
    keys(target, "abi apiLevel buildFingerprint")
    api = integer(target["apiLevel"], "apiLevel")
    require(1 <= api <= 999 and matches(r"[A-Za-z0-9._-]{1,32}", target["abi"])
            and matches(r"[!-~]{1,255}", target["buildFingerprint"]),
            "ROM target fields are invalid")
    require((version == 1 and api in (27, 37)) or
            (version == 2 and (api == 33 or (api == 27 and runtime == "appzygote"))),
            "ROM schema/runtime/API profile is unsupported")
    if import_profile:
        require(runtime == "direct", "ROM profile mismatch: runtime=" + runtime)


def unb64(value):
    require(matches(r"[A-Za-z0-9_-]+", value) and len(value) % 4 != 1,
            "invalid unpadded base64url")
    return base64.urlsafe_b64decode(value + "=" * ((-len(value)) % 4))


def b64(data):
    return base64.urlsafe_b64encode(data).decode("ascii").rstrip("=")


def signature_message(manifest_bytes, version):
    return ("Twoyi ROM manifest v%d\0" % version).encode("ascii") + \
        struct.pack("<I", len(manifest_bytes)) + manifest_bytes


def crypto(operation, key, message, signature):
    proc = subprocess.run(["java", "-cp", str(HERE), "RomCrypto", operation,
                           str(key), str(message), str(signature)], capture_output=True, text=True)
    require(proc.returncode == 0, "ROM signature is invalid or crypto failed: " + proc.stderr.strip())


def read_exact(stream, size):
    data = stream.read(size)
    require(len(data) == size, "truncated ROM artifact")
    return data


def read_record(stream, magic, limit):
    found, length = struct.unpack("<II", read_exact(stream, 8))
    require(found == magic and 0 < length <= limit, "invalid ROM skippable frame")
    data = read_exact(stream, length)
    return data, decode_json(data, limit)


def envelope(path):
    with open(path, "rb") as stream:
        raw, manifest = read_record(stream, 0x184D2A53, 16384)
        signature_raw, signature = read_record(stream, 0x184D2A54, 1024)
        return raw, manifest, signature_raw, signature, stream.tell()


def check_signature(raw, manifest, signature, trust_path):
    keys(signature, "algorithm keyId schemaVersion signature")
    require(type(signature["schemaVersion"]) is int and signature["schemaVersion"] == 1
            and signature["algorithm"] == "ecdsa-p256-sha256"
            and matches(r"sha256:[0-9a-f]{64}", signature["keyId"]),
            "ROM signature record is malformed")
    der = unb64(signature["signature"])
    require(8 <= len(der) <= 80, "ROM P-256 DER signature size outside contract")
    trust = decode_json(pathlib.Path(trust_path).read_bytes(), 65536, False)
    keys(trust, "keys schemaVersion")
    require(type(trust["schemaVersion"]) is int and trust["schemaVersion"] == 1
            and type(trust["keys"]) is list, "ROM trust store schema mismatch")
    previous = ""
    selected = None
    for entry in trust["keys"]:
        keys(entry, "channel keyId spki")
        require(entry["channel"] in ("release", "debug") and
                matches(r"sha256:[0-9a-f]{64}", entry["keyId"]) and
                entry["keyId"] > previous, "ROM trust key is malformed or unsorted")
        spki = unb64(entry["spki"])
        require(entry["keyId"] == "sha256:" + hashlib.sha256(spki).hexdigest(),
                "ROM trust keyId does not match SPKI DER")
        previous = entry["keyId"]
        if entry["keyId"] == signature["keyId"]:
            selected = entry
    require(selected is not None, "ROM signature key is not trusted: " + signature["keyId"])
    require(selected["channel"] == manifest["channel"], "ROM signing key role/channel mismatch")
    with tempfile.TemporaryDirectory(prefix="crypto-", dir=HERE) as temporary:
        folder = pathlib.Path(temporary)
        public = folder / "public.der"
        message = folder / "message.bin"
        sig = folder / "signature.der"
        public.write_bytes(unb64(selected["spki"]))
        message.write_bytes(signature_message(raw, manifest["schemaVersion"]))
        sig.write_bytes(der)
        crypto("verify", public, message, sig)


def frame_info(path, offset, expected_size):
    with open(path, "rb") as stream:
        stream.seek(offset)
        require(read_exact(stream, 4) == bytes.fromhex("28b52ffd"), "ROM data frame is not zstd")
        descriptor = read_exact(stream, 1)[0]
        require(descriptor & 24 == 0, "ROM zstd descriptor uses reserved bits")
        single = (descriptor >> 5) & 1
        require(descriptor & 4, "ROM zstd checksum is required")
        if not single:
            wd = read_exact(stream, 1)[0]
            base = 1 << ((wd >> 3) + 10)
            window = base + (base >> 3) * (wd & 7)
        dictionary_size = (0, 1, 2, 4)[descriptor & 3]
        dictionary = int.from_bytes(read_exact(stream, dictionary_size), "little")
        size_bytes = (single, 2, 4, 8)[descriptor >> 6]
        require(size_bytes, "ROM zstd frame omits Frame_Content_Size")
        content_size = int.from_bytes(read_exact(stream, size_bytes), "little")
        if size_bytes == 2:
            content_size += 256
        if single:
            window = content_size
        require(1 <= content_size <= MAX_DECODED and window <= 134217728,
                "ROM zstd content/window/checksum contract mismatch")
        require(content_size == expected_size, "ROM zstd content size differs from manifest")
        end = pathlib.Path(path).stat().st_size
        blocks = 0
        while True:
            block = int.from_bytes(read_exact(stream, 3), "little")
            kind, length = (block >> 1) & 3, block >> 3
            require(kind != 3, "ROM zstd frame uses reserved block type")
            require(length <= 131072, "invalid zstd block size")
            stored = 1 if kind == 1 else length
            require(stream.tell() + stored <= end, "ROM zstd block is truncated")
            stream.seek(stored, 1)
            blocks += 1
            if block & 1:
                break
        read_exact(stream, 4)
        require(stream.tell() == end, "ROM artifact must end after exactly one zstd frame")
        return dict(contentSize=content_size, windowSize=window, dictionaryId=dictionary, blocks=blocks)


def hash_file(path, offset=0):
    digest = hashlib.sha256()
    with open(path, "rb") as stream:
        stream.seek(offset)
        while chunk := stream.read(1024 * 1024):
            digest.update(chunk)
    return digest.hexdigest()


def decoded_hash(path):
    proc = subprocess.Popen(["zstd", "-qdc", str(path)], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    digest, size = hashlib.sha256(), 0
    while chunk := proc.stdout.read(1024 * 1024):
        size += len(chunk)
        if size > MAX_DECODED:
            proc.kill()
            proc.wait()
            raise ValueError("decoded payload exceeds limit")
        digest.update(chunk)
    error = proc.stderr.read().decode(errors="replace")
    require(proc.wait() == 0, "zstd decompression/checksum failed: " + error)
    return digest.hexdigest(), size


def verify(path, trust_path):
    raw, manifest, _, signature, offset = envelope(path)
    validate_manifest(manifest)
    check_signature(raw, manifest, signature, trust_path)
    root = manifest["rootfs"]
    info = frame_info(path, offset, root["decodedSize"])
    require(hash_file(path, offset) == root["zstdFrameSha256"], "zstdFrameSha256 mismatch")
    decoded, size = decoded_hash(path)
    require(size == root["decodedSize"] and decoded == root["decodedSha256"],
            "decodedSize/decodedSha256 mismatch")
    return dict(result="PASS", verifier="offline reference; Android JNI NOT_RUN",
                schemaVersion=manifest["schemaVersion"], apiLevel=manifest["target"]["apiLevel"],
                runtime=manifest.get("runtime", "direct"), dataOffset=offset, **info)


def pack(template_path, zstd_path, private_path, spki_path, output):
    manifest = json.loads(pathlib.Path(template_path).read_text())
    decoded, size = decoded_hash(zstd_path)
    manifest["rootfs"]["decodedSha256"] = decoded
    manifest["rootfs"]["decodedSize"] = size
    manifest["rootfs"]["zstdFrameSha256"] = hash_file(zstd_path)
    validate_manifest(manifest)
    frame_info(zstd_path, 0, size)
    raw = canonical(manifest)
    require(len(raw) <= 16384, "manifest too large")
    with tempfile.TemporaryDirectory(prefix="sign-", dir=HERE) as temporary:
        folder = pathlib.Path(temporary)
        message, signature = folder / "message.bin", folder / "signature.der"
        message.write_bytes(signature_message(raw, manifest["schemaVersion"]))
        crypto("sign", private_path, message, signature)
        crypto("verify", spki_path, message, signature)
        record = canonical(dict(algorithm="ecdsa-p256-sha256",
            keyId="sha256:" + hash_file(spki_path), schemaVersion=1, signature=b64(signature.read_bytes())))
    # Exclusive create: keep prior artifacts and inputs intact.
    with open(output, "xb") as stream:
        for magic, data in ((0x184D2A53, raw), (0x184D2A54, record)):
            stream.write(struct.pack("<II", magic, len(data)))
            stream.write(data)
        with open(zstd_path, "rb") as source:
            while chunk := source.read(1024 * 1024):
                stream.write(chunk)
    return dict(result="PACKED", output=str(output), keyId=json.loads(record)["keyId"],
                note="Requires this key in the receiving App trust store")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    inspect = commands.add_parser("inspect")
    inspect.add_argument("artifact")
    check = commands.add_parser("verify")
    check.add_argument("artifact")
    check.add_argument("trust_store")
    build = commands.add_parser("pack")
    for name in ("template", "zstd_frame", "private_pk8", "public_spki", "output"):
        build.add_argument(name)
    args = parser.parse_args()
    try:
        if args.command == "inspect":
            _, manifest, _, signature, offset = envelope(args.artifact)
            result = dict(manifest=manifest, signature=signature, dataOffset=offset,
                          verification="NOT_RUN")
        elif args.command == "verify":
            result = verify(args.artifact, args.trust_store)
        else:
            result = pack(args.template, args.zstd_frame, args.private_pk8, args.public_spki, args.output)
        print(json.dumps(result, ensure_ascii=False, indent=2))
    except (ValueError, OSError, KeyError, TypeError, RecursionError) as error:
        print("FAIL: " + str(error), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
