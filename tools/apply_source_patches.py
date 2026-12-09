#!/usr/bin/env python3
"""Apply a hash-guarded patch manifest (patches/sdk.json or patches/generated.json).

The Linux/macOS counterpart of tools/Apply-SourcePatches.ps1, with the same rules:
every listed file must be the expected raw revision (or already patched), every
result must match its recorded hash, and nothing is written unless all files
pass. Text is compared with LF line endings and written as UTF-8 without a BOM.

usage: apply_source_patches.py <directory> <manifest.json>
"""
import hashlib
import json
import os
import subprocess
import sys


def digest(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest().upper()


def read_text(path: str) -> str:
    with open(path, "rb") as f:
        data = f.read()
    return data.decode("utf-8-sig").replace("\r\n", "\n")


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    root = os.path.realpath(sys.argv[1])
    with open(sys.argv[2], "rb") as f:
        spec = json.loads(f.read().decode("utf-8-sig"))
    if spec.get("schemaVersion") != 1:
        raise SystemExit("Unsupported patch manifest")
    pending = []
    for entry in spec["files"]:
        name = entry["file"]
        if name.startswith("/") or ".." in name or (len(name) > 1 and name[1] == ":"):
            raise SystemExit("Invalid patch filename")
        path = os.path.realpath(os.path.join(root, name))
        if not path.startswith(root + os.sep):
            raise SystemExit("Patch escaped root")
        text = read_text(path)
        current = digest(text)
        if current == entry["patchedSha256"]:
            continue
        if current != entry["rawSha256"]:
            # A git checkout patched by an older manifest: take the file back to
            # its committed revision and use it only if that is the raw source.
            restored = False
            if os.path.isdir(os.path.join(root, ".git")):
                if subprocess.run(["git", "-C", root, "checkout", "HEAD", "--", name],
                                  stderr=subprocess.DEVNULL).returncode == 0:
                    text = read_text(path)
                    restored = digest(text) == entry["rawSha256"]
            if not restored:
                raise SystemExit(f"Unexpected source revision: {name}. No files were changed.")
            print(f"Restored the committed {name} before patching it again.")
        if entry["patchedSha256"] == "PENDING":
            raise SystemExit(f"Patched hash not yet recorded: {name} (record it on Windows with "
                             "tools/Regenerate.ps1 -RecordPendingHashes). No files were changed.")
        lines = text.split("\n")
        # Highest index first, so earlier indices stay valid (stable for ties).
        for edit in sorted(entry["edits"], key=lambda e: e["index"], reverse=True):
            index, remove = edit["index"], edit["remove"]
            if index < 0 or remove < 0 or index + remove > len(lines):
                raise SystemExit("Invalid patch range")
            lines[index:index + remove] = edit["insert"]
        result = "\n".join(lines)
        if digest(result) != entry["patchedSha256"]:
            raise SystemExit(f"Patched hash mismatch: {name}. No files were changed.")
        pending.append((path, result))
    for path, result in pending:
        with open(path, "wb") as f:
            f.write(result.encode("utf-8"))
    print(f"Verified {len(spec['files'])} files; applied {len(pending)} deterministic patches.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
