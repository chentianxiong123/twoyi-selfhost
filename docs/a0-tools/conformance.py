#!/usr/bin/env python3
"""Reproducible A-0 evidence against real ROM bytes plus a tiny lab fixture."""
import copy
import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile

import rom_artifact as rom


def main():
    original, official_trust, work = map(pathlib.Path, sys.argv[1:])
    work.mkdir(parents=True, exist_ok=True)
    count = 0

    def check(label, operation, expected_error=None):
        nonlocal count
        try:
            result = operation()
        except ValueError as error:
            if expected_error is None or expected_error not in str(error):
                raise
            result = "EXPECTED REJECTION: " + str(error).splitlines()[0]
        else:
            if expected_error is not None:
                raise AssertionError(label + " unexpectedly accepted")
        count += 1
        print(json.dumps(dict(test=label, result="PASS", observed=result), ensure_ascii=False), flush=True)

    check("official original: signature, single frame, payload hashes",
          lambda: rom.verify(original, official_trust))
    raw, manifest, _, signature, _ = rom.envelope(original)
    altered = copy.deepcopy(manifest)
    altered["romVersion"] = "tampered-version"
    check("canonical manifest tampering invalidates official signature",
          lambda: rom.check_signature(rom.canonical(altered), altered, signature, official_trust),
          "ROM signature is invalid")

    with tempfile.TemporaryDirectory(prefix="conformance-", dir=work) as temporary:
        folder = pathlib.Path(temporary)
        private, public = folder / "private.pk8", folder / "public.der"
        subprocess.run(["java", "-cp", str(rom.HERE), "RomCrypto", "gen",
                        str(private), str(public)], check=True)
        private.chmod(0o600)
        spki = public.read_bytes()
        lab_trust = folder / "lab-trust.json"
        trust = dict(schemaVersion=1, keys=[dict(channel="debug",
            keyId="sha256:" + hashlib.sha256(spki).hexdigest(), spki=rom.b64(spki))])
        lab_trust.write_bytes(rom.canonical(trust))
        # Only a marker: deliberately no Android init or bootable rootfs.
        staging = folder / "staging"
        (staging / "rootfs").mkdir(parents=True)
        (staging / "rootfs" / "A0-FORMAT-ONLY").write_text("not a bootable Android ROM\n")
        tar = folder / "rootfs.tar"
        subprocess.run(["tar", "--format=ustar", "--sort=name", "--mtime=@0",
                        "--owner=0", "--group=0", "--numeric-owner", "-cf", str(tar),
                        "-C", str(staging), "rootfs"], check=True)
        zstd = folder / "rootfs.zst"
        subprocess.run(["zstd", "-q", "--check", "-3", str(tar), "-o", str(zstd)], check=True)
        output = folder / "rootfs_3rd.zst"
        template = rom.HERE / "api33-manifest.template.json"
        check("construct schema v2/API33/direct signed lab artifact",
              lambda: rom.pack(template, zstd, private, public, output))
        check("lab artifact rejected against official APK trust store",
              lambda: rom.verify(output, official_trust), "ROM signature key is not trusted")
        check("lab artifact accepted by offline verifier with lab trust",
              lambda: rom.verify(output, lab_trust))

        trust["keys"][0]["channel"] = "release"
        wrong_role = folder / "wrong-role.json"
        wrong_role.write_bytes(rom.canonical(trust))
        check("trusted key with wrong channel rejected",
              lambda: rom.verify(output, wrong_role), "role/channel mismatch")

        trailing = folder / "trailing.zst"
        trailing.write_bytes(output.read_bytes() + b"x")
        check("trailing byte rejected", lambda: rom.verify(trailing, lab_trust),
              "exactly one zstd frame")
        concatenated = folder / "concatenated.zst"
        concatenated.write_bytes(output.read_bytes() + zstd.read_bytes())
        check("second data frame rejected", lambda: rom.verify(concatenated, lab_trust),
              "exactly one zstd frame")

        changed = bytearray(output.read_bytes())
        changed[-1] ^= 1
        damaged = folder / "damaged.zst"
        damaged.write_bytes(changed)
        check("payload checksum byte change caught by signed frame hash",
              lambda: rom.verify(damaged, lab_trust), "zstdFrameSha256 mismatch")

        _, lab_manifest, _, _, _ = rom.envelope(output)
        unknown_field = copy.deepcopy(lab_manifest)
        unknown_field["extra"] = 1
        check("unknown manifest field rejected", lambda: rom.validate_manifest(unknown_field),
              "keys mismatch")
        appzygote = copy.deepcopy(lab_manifest)
        appzygote["runtime"] = "appzygote"
        check("API33 appzygote rejected by actual importer profile",
              lambda: rom.validate_manifest(appzygote), "ROM profile mismatch")
        old_schema = copy.deepcopy(lab_manifest)
        old_schema["schemaVersion"] = 1
        del old_schema["runtime"]
        check("schema v1 API33 rejected", lambda: rom.validate_manifest(old_schema),
              "API profile is unsupported")
        paths = copy.deepcopy(lab_manifest)
        paths["rootfs"]["artifacts"] = ["system/../boot.odex"]
        check("noncanonical immutable artifact path rejected", lambda: rom.validate_manifest(paths),
              "path is not canonical")
        check("noncanonical JSON rejected",
              lambda: rom.decode_json(json.dumps(lab_manifest).encode(), 16384),
              "JSON is not canonical")

        # Retain only public lab evidence and the tiny artifact; never private keys.
        for source in (output, lab_trust, public):
            (work / source.name).write_bytes(source.read_bytes())
        subprocess.run(["tar", "--zstd", "-tf", str(output)], check=True)
    print(json.dumps(dict(result="PASS", checks=count, Android_JNI="NOT_RUN",
                          Android_13_boot="NOT_RUN")), flush=True)


if __name__ == "__main__":
    main()
