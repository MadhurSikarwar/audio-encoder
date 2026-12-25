"""Writes the lists of Python packages that separation needs, each with its version and the SHA-256 of its files.

Usage: python scripts/lock.py [--check]
Reads only the listings of pypi.org and download.pytorch.org. To move to other versions, change PACKAGES, run this, install
with helper/setup.ps1, and separate a song. With --check nothing is written, and the lists are compared with known problems
from osv.dev.
"""
import json
import re
import sys
import urllib.request
from pathlib import Path

PYTHONS = ("cp311", "cp312", "cp313")
TORCH = {"torch": "2.6.0", "torchaudio": "2.6.0"}
INDEX = {"cpu": "https://download.pytorch.org/whl/cpu", "cu124": "https://download.pytorch.org/whl/cu124"}
PACKAGES = {
    "antlr4-python3-runtime": "4.9.3", "cloudpickle": "3.1.2", "colorama": "0.4.6", "demucs": "4.0.1", "dora-search": "0.1.12",
    "einops": "0.8.2", "filelock": "3.29.0", "fsspec": "2026.4.0", "jinja2": "3.1.6", "julius": "0.2.8", "lameenc": "1.8.2",
    "markupsafe": "3.0.3", "mpmath": "1.3.0", "networkx": "3.3", "numpy": "2.4.2", "omegaconf": "2.3.1", "openunmix": "1.3.0",
    "packaging": "26.0", "pyyaml": "6.0.3", "retrying": "1.4.2", "setuptools": "81.0.0", "soxr": "1.1.0", "submitit": "1.5.4",
    "sympy": "1.13.1", "tqdm": "4.67.3", "treetable": "0.2.6", "typing-extensions": "4.15.0", "wheel": "0.46.3",
}
FIRST = ("setuptools", "wheel", "packaging")  # what builds the few packages that come as source
HELPER = Path(__file__).resolve().parents[1] / "helper"


def get(url: str, data: bytes | None = None) -> str:
    q = urllib.request.Request(url, data=data, headers={"User-Agent": "lock-script", "Content-Type": "application/json"})
    with urllib.request.urlopen(q, timeout=60) as r:
        return r.read().decode()


def fits(name: str) -> bool:
    """A wheel for 64-bit Windows and a Python that the setup uses."""
    if not name.endswith(".whl"):
        return False
    python, abi, platform = name[:-4].split("-")[-3:]
    if platform not in ("any", "win_amd64"):
        return False
    if "abi3" in abi or python.startswith("py"):
        return not python.startswith("py2-")
    return any(p in python.split(".") for p in PYTHONS) and not abi.endswith("t")


def from_pypi(name: str, version: str) -> list[str]:
    files = json.loads(get(f"https://pypi.org/pypi/{name}/{version}/json"))["urls"]
    good = [f for f in files if fits(f["filename"])] or [f for f in files if f["packagetype"] == "sdist"]
    if not good:
        raise SystemExit(f"No file of {name} {version} fits")
    return sorted(f["digests"]["sha256"] for f in good)


def from_pytorch(kind: str, name: str, version: str) -> list[str]:
    page = get(f"{INDEX[kind]}/{name}/")
    found = {}
    for link, digest in re.findall(r'href="([^"#]+)#sha256=([0-9a-f]{64})"', page):
        f = link.rsplit("/", 1)[-1].replace("%2B", "+")
        if f.startswith(f"{name}-{version}+{kind}-") and fits(f):
            found[f] = digest
    if len(found) != len(PYTHONS):
        raise SystemExit(f"{name} {version}+{kind}: {sorted(found)}")
    return sorted(found.values())


def entry(name: str, version: str, digests: list[str]) -> str:
    return f"{name}=={version}" + "".join(f" \\\n    --hash=sha256:{d}" for d in digests) + "\n"


def main() -> None:
    if "--check" in sys.argv:
        bad = 0
        for name, version in {**PACKAGES, **TORCH}.items():
            r = json.loads(get("https://api.osv.dev/v1/query", json.dumps({"version": version, "package": {"name": name, "ecosystem": "PyPI"}}).encode()))
            for v in r.get("vulns", []):
                bad += 1
                fixed = sorted({e["fixed"] for a in v.get("affected", []) for g in a.get("ranges", []) for e in g.get("events", []) if "fixed" in e})
                print(f"{name} {version}: {v['id']} {', '.join(v.get('aliases', []))} {v.get('summary', '')} (fixed in {', '.join(fixed) or 'none'})")
        print(f"{bad} known problems")
        return
    head = "# Made by scripts/lock.py. Every file is checked against its SHA-256 before it is installed.\n"
    pypi = {n: entry(n, v, from_pypi(n, v)) for n, v in PACKAGES.items()}
    (HELPER / "requirements-build.txt").write_text(head + "".join(pypi[n] for n in FIRST), newline="\n")
    (HELPER / "requirements.txt").write_text(head + "".join(t for n, t in pypi.items() if n not in FIRST), newline="\n")
    for kind in INDEX:
        text = "".join(entry(n, f"{v}+{kind}", from_pytorch(kind, n, v)) for n, v in TORCH.items())
        (HELPER / f"requirements-{kind}.txt").write_text(head + text, newline="\n")
    print("Written")


if __name__ == "__main__":
    main()
