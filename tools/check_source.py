"""Inspect the Git index, or all files in an unpacked source-only ZIP."""
import argparse
import ast
import json
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
ALLOWED = re.compile(
    r"(?:\.gitignore|\.gitattributes|README\.md|LICENSE(?:\.md)?|requirements-test\.txt|"
    r"Build\.ps1|Set-ScanInference\.ps1|\.github/workflows/check\.yml|"
    r"docs/[\w-]+\.(?:md|csv)|tools/[\w-]+\.py|"
    r"src/(?:mgx/)?[\w-]+\.(?:cpp|hpp|h|inc|def|hip|py|ps1)|"
    r"src/(?:mgx/cache|gpu_panel|scan_rgb)\.json|tests/reference\.json|"
    r"tests/[\w-]+\.(?:cpp|py|ps1))"
)
PRIVATE = re.compile(
    r"(?i)(?:[a-z]:[\\/]+users[\\/]|/home/[a-z0-9_.-]+/|project_\d{8}_\d{6}|"
    r"\b(?:gh[pousr]_|github_pat_)[\w]{20,}|-----BEGIN (?:RSA |EC )?PRIVATE KEY-----|"
    r"deviceInstanceSha256[\"']\s*:\s*[\"'][a-f0-9]{64})"
)


def index_files():
    def git(*args):
        return subprocess.check_output(["git", *args], cwd=ROOT)
    for record in git("ls-files", "--stage", "-z").split(b"\0"):
        if not record:
            continue
        meta, name = record.split(b"\t", 1)
        mode, blob, stage = meta.split()
        if mode not in (b"100644", b"100755") or stage != b"0":
            raise ValueError("unexpected file mode or unresolved merge")
        yield name.decode(), git("cat-file", "blob", blob.decode())


def archive_files():
    for file in ROOT.rglob("*"):
        if file.is_symlink():
            raise ValueError("unexpected link")
        if file.is_file():
            yield file.relative_to(ROOT).as_posix(), file.read_bytes()


def validate(files):
    required = {"README.md", "Build.ps1", "src/launcher.cpp", "src/interop.cpp",
                "docs/coverage.csv", "docs/kernels.csv", "tests/run-s1-safe.ps1"}
    if not required <= files.keys():
        raise ValueError(f"missing files: {sorted(required - files.keys())}")
    for name, data in files.items():
        path = Path(name)
        if not ALLOWED.fullmatch(name) or len(data) > 512 * 1024 or b"\0" in data:
            raise ValueError(f"unexpected payload: {name}")
        text = data.decode("utf-8-sig")
        if PRIVATE.search(text):
            raise ValueError(f"review local identifiers or credentials in {name}")
        if path.suffix == ".py":
            ast.parse(text, filename=name)
        if path.suffix == ".json":
            json.loads(text)
        if path.suffix == ".md":
            for link in re.findall(r"\]\(([^)]+)\)", text):
                if link.startswith(("https://", "#")):
                    continue
                target = (ROOT / path.parent / link.split("#")[0]).resolve()
                if target.relative_to(ROOT).as_posix() not in files:
                    raise ValueError(f"broken link in {name}: {link}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", action="store_true", help="check an unpacked ZIP without Git")
    args = parser.parse_args()
    payload = dict(archive_files() if args.archive else index_files())
    try:
        validate(payload)
    except ValueError as exc:
        sys.exit(str(exc))
    print(f"PASS source checks: {len(payload)} files, {sum(map(len, payload.values()))} bytes")
