"""Writes the lists of Python packages that separation needs, each with its version and the SHA-256 of its files, and a list
of everything that Yosegi is made of and uses (docs/sbom.cdx.json, CycloneDX).

Usage: python scripts/lock.py [--check]
Reads only the listings of pypi.org and download.pytorch.org. To move to other versions, change PACKAGES, run this, install
with helper/setup.ps1, and separate a song. With --check nothing is written. The versions are compared
with the known problems on osv.dev, and it ends with 1 if there are any.
"""
import json
import re
import sys
import time
import urllib.request
from pathlib import Path

PYTHONS = ("cp311", "cp312", "cp313")
TORCH = {"torch": "2.14.1"}
INDEX = {"cpu": "https://download.pytorch.org/whl/cpu", "cu126": "https://download.pytorch.org/whl/cu126"}
# Demucs itself asks for more, to read and write files, to show progress and to download models. The helper does that on its own, so they are left out.
PACKAGES = {
    "demucs": "4.1.0", "einops": "0.8.2", "julius": "0.2.8", "numpy": "2.4.2", "soxr": "1.2.0",
    "filelock": "4.7.0", "fsspec": "2026.9.0", "jinja2": "3.1.6", "markupsafe": "3.0.4", "mpmath": "1.3.0", "networkx": "3.6.1", "setuptools": "84.2.1",
    "sympy": "1.14.0", "typing-extensions": "4.16.0",
}
EXPLAINED: set[str] = set()  # advisories that do not matter here. Each has its reason in docs/HARDENING.md
HELPER = Path(__file__).resolve().parents[1] / "helper"


def get(url: str, data: bytes | None = None) -> str:
    q = urllib.request.Request(url, data=data, headers={"User-Agent": "lock-script", "Content-Type": "application/json"})
    for attempt in range(6):
        try:
            with urllib.request.urlopen(q, timeout=60) as r:
                return r.read().decode()
        except OSError as e:
            if getattr(e, "code", 500) < 500 or attempt == 5:
                raise
            time.sleep(1 + attempt)
    raise AssertionError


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
    """Wheels only. A package that comes as source would run its own program while it is installed."""
    good = [f for f in json.loads(get(f"https://pypi.org/pypi/{name}/{version}/json"))["urls"] if fits(f["filename"]) and not f.get("yanked")]
    if not good:
        raise SystemExit(f"No wheel of {name} {version} fits")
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


def sbom(digests: dict[str, list[str]]) -> dict:
    """The parts of the program, and what it installs or starts."""
    root = HELPER.parent
    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    juce, commit = re.search(r"JUCE_VERSION ([\d.]+)", cmake)[1], re.search(r"GIT_TAG ([0-9a-f]{40})", cmake)[1]
    version = re.search(r"project\(Yosegi VERSION ([\d.]+)", cmake)[1]
    weights = dict(re.findall(r'"([0-9a-f]{8})": "([0-9a-f]{64})"', (HELPER / "separate.py").read_text(encoding="utf-8")))
    parts = [
        {"type": "library", "name": "JUCE", "version": juce, "purl": f"pkg:github/juce-framework/JUCE@{commit}", "scope": "required", "licenses": [{"license": {"id": "AGPL-3.0-only"}}], "description": "Compiled in, together with the VST3 SDK that comes with it"},
        {"type": "file", "name": "IBM Plex Sans Condensed", "scope": "required", "licenses": [{"license": {"id": "OFL-1.1"}}], "description": "Compiled in"},
        {"type": "application", "name": "FFmpeg", "version": "8.1.1", "scope": "optional", "description": "A program of its own, installed with winget. This is the version that was tested, and later ones are not refused"},
    ]
    for n, v in {**PACKAGES, **TORCH}.items():
        parts.append({"type": "library", "name": n, "version": v, "purl": f"pkg:pypi/{n}@{v}", "scope": "optional", "properties": [{"name": "yosegi:sha256", "value": d} for d in digests[n]]})
    for n, d in sorted(weights.items()):
        parts.append({"type": "machine-learning-model", "name": f"demucs {n}", "scope": "optional", "hashes": [{"alg": "SHA-256", "content": d}]})
    return {"bomFormat": "CycloneDX", "specVersion": "1.6", "version": 1, "metadata": {"component": {"type": "application", "name": "Yosegi", "version": version}}, "components": parts}


def main() -> None:
    if "--check" in sys.argv:
        bad = 0
        for name, version in {**PACKAGES, **TORCH}.items():
            r = json.loads(get("https://api.osv.dev/v1/query", json.dumps({"version": version, "package": {"name": name, "ecosystem": "PyPI"}}).encode()))
            for v in r.get("vulns", []):
                if v["id"] in EXPLAINED:
                    continue
                bad += 1
                fixed = sorted({e["fixed"] for a in v.get("affected", []) for g in a.get("ranges", []) for e in g.get("events", []) if "fixed" in e})
                print(f"{name} {version}: {v['id']} {', '.join(v.get('aliases', []))} {v.get('summary', '')} (fixed in {', '.join(fixed) or 'none'})")
        print(f"{bad} known problems that docs/HARDENING.md does not explain")
        raise SystemExit(1 if bad else 0)
    head = "# Made by scripts/lock.py. Every file is checked against its SHA-256 before it is installed.\n"
    digests = {n: from_pypi(n, v) for n, v in PACKAGES.items()}
    pypi = {n: entry(n, v, digests[n]) for n, v in PACKAGES.items()}
    (HELPER / "requirements.txt").write_text(head + "".join(pypi.values()), newline="\n")
    for kind in INDEX:
        text = ""
        for n, v in TORCH.items():
            found = from_pytorch(kind, n, v)
            digests[n] = digests.get(n, []) + found
            text += entry(n, f"{v}+{kind}", found)
        (HELPER / f"requirements-{kind}.txt").write_text(head + text, newline="\n")
    (HELPER.parent / "docs" / "sbom.cdx.json").write_text(json.dumps(sbom(digests), indent=1) + "\n", newline="\n")
    print("Written")


if __name__ == "__main__":
    main()
