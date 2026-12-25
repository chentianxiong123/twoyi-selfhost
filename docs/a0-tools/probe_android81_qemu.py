#!/usr/bin/env python3
"""Run old Twoyi 8.1 guest programs; this does not boot Android."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import resource
import shutil
import subprocess


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def resolve_guest(root, path):
    for _ in range(16):
        if not path.is_symlink():
            return path
        target = os.readlink(path)
        path = root / target.lstrip("/") if target.startswith("/") else path.parent / target
    raise ValueError("guest symlink loop")


def limits():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    resource.setrlimit(resource.RLIMIT_CPU, (8, 8))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("root", "qemu", "runner", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--probe-exec", action="store_true")
    args = parser.parse_args()
    root, qemu, runner, out = (getattr(args, k).resolve() for k in ("root", "qemu", "runner", "out"))
    out.mkdir(parents=True, exist_ok=True)
    prefix, inputs = out / "prefix", out / "inputs"
    prefix.mkdir(exist_ok=True)
    inputs.mkdir(exist_ok=True)
    links = {"system": root / "system", "vendor": root / "vendor", "data/data/io.twoyi/rootfs": root}
    for relative, target in links.items():
        link = prefix / relative
        link.parent.mkdir(parents=True, exist_ok=True)
        if not link.is_symlink():
            link.symlink_to(target, target_is_directory=True)
        elif link.resolve() != target:
            raise ValueError("unexpected prefix symlink: " + str(link))
    toybox = resolve_guest(root, root / "system/bin/toybox")
    shell = resolve_guest(root, root / "system/bin/sh")
    for name, source in (("true", toybox), ("false", toybox), ("sh", shell)):
        shutil.copy2(source, inputs / name)
        if digest(source) != digest(inputs / name):
            raise ValueError("input copy mismatch")
    env = {k: v for k, v in os.environ.items() if not k.startswith(("P0_", "QEMU_", "LD_"))}
    observations = []

    def run(label, command, expected_code, expected_stdout=None, stdin=None, own=False):
        case_env = dict(env)
        if own:
            case_env["P0_INTERP"] = str(root / "system/bin/linker64")
        command = [str(x) for x in command]
        try:
            p = subprocess.run(command, input=stdin, env=case_env, capture_output=True,
                               timeout=12, preexec_fn=limits)
            rc, stdout, stderr = p.returncode, p.stdout, p.stderr
        except subprocess.TimeoutExpired as error:
            rc, stdout, stderr = "TIMEOUT", error.stdout or b"", error.stderr or b""
        (out / (label + ".stdout")).write_bytes(stdout)
        (out / (label + ".stderr")).write_bytes(stderr)
        log = stderr.decode(errors="replace")
        failures = [line for line in log.splitlines() if
                    "CANNOT LINK EXECUTABLE" in line or "Fatal signal" in line or
                    "failed to spawn debuggerd" in line or ": not found" in line or
                    re.match(r"^--- SIG(?:SEGV|ILL|BUS|IOT|ABRT)", line)]
        passed = rc == expected_code and not failures
        if expected_stdout is not None:
            passed = passed and stdout == expected_stdout
        record = {"label": label, "command": command, "returncode": rc,
                  "expected_code": expected_code, "status": "PASS" if passed else "FAIL",
                  "stdout": stdout.decode(errors="replace"), "failure_markers": failures,
                  "environment_additions": {k: v for k, v in case_env.items() if env.get(k) != v},
                  "stdin_sha256": hashlib.sha256(stdin).hexdigest() if stdin else None,
                  "property_path_syscalls": [line for line in log.splitlines() if "build.prop" in line]}
        observations.append(record)
        print(label, record["status"], "exit", rc, flush=True)

    base = [qemu, "-strace", "-L", prefix]
    for name, code in (("true", 0), ("false", 1)):
        run("direct-" + name, base + [toybox, name], code)
        run("own-runner-" + name, base + [runner, inputs / name], code, own=True)
    run("direct-echo", base + [toybox, "echo", "ANDROID81_QEMU_OK"], 0, b"ANDROID81_QEMU_OK\n")
    script = b'''found=
while IFS= read -r line; do
  case "$line" in
    ro.build.version.release=*) echo "$line"; found=1; break;;
  esac
done < /system/build.prop
[ "$found" = 1 ] || exit 41
echo ANDROID81_SHELL_OK
exit 0
'''
    (out / "shell-builtins-probe.sh").write_bytes(script)
    expected = b"ro.build.version.release=8.1.0\nANDROID81_SHELL_OK\n"
    run("direct-shell-builtins", base + [shell], 0, expected, script)
    run("own-runner-shell-builtins", base + [runner, inputs / "sh"], 0, expected, script, own=True)
    if args.probe_exec:
        exec_script = b"exec /system/bin/toybox echo ANDROID81_EXEC_OK\n"
        (out / "shell-exec-probe.sh").write_bytes(exec_script)
        run("own-runner-shell-exec", base + [runner, inputs / "sh"], 0,
            b"ANDROID81_EXEC_OK\n", exec_script, own=True)
    manifest = {"scope": "QEMU userspace diagnostic, not Android boot or self-owned path isolation",
                "root": str(root), "prefix_links": {k: str(v) for k, v in links.items()},
                "source_sha256": {str(p): digest(p) for p in (toybox, shell, root / "system/bin/linker64",
                                                              root / "system/lib64/libc.so")},
                "runner_sha256": digest(runner), "script_sha256": digest(Path(__file__)),
                "observations": observations}
    (out / "observations.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n")


if __name__ == "__main__":
    main()
