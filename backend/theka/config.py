import os
import shutil
from pathlib import Path

HOME = Path(os.environ.get("THEKA_HOME") or Path.home() / ".theka")
CACHE = HOME / "cache"
PCM = CACHE / "pcm"
VARIANTS = CACHE / "variants"
PEAKS = CACHE / "peaks"
SPECTRA = CACHE / "spectra"
BOUNCES = CACHE / "bounces"
STEMS = HOME / "stems"
AUTOSAVE = HOME / "autosave"
DB = HOME / "theka.db"

FFMPEG = os.environ.get("THEKA_FFMPEG") or shutil.which("ffmpeg") or "ffmpeg"
FFPROBE = os.environ.get("THEKA_FFPROBE") or shutil.which("ffprobe") or "ffprobe"

# Keeps child consoles from flashing up on Windows.
NO_WINDOW = 0x08000000 if os.name == "nt" else 0


def ensure_dirs() -> None:
    for d in (PCM, VARIANTS, PEAKS, SPECTRA, BOUNCES, STEMS, AUTOSAVE):
        d.mkdir(parents=True, exist_ok=True)
