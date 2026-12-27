"""Settings and preset catalog shared by the Nuclear view and the local renderer."""

import json
from pathlib import Path
import random
import threading

PRESET_ROOT = Path("/usr/share/projectM/presets")
QUALITIES = {"baja": (480, 270), "media": (720, 405), "alta": (960, 540)}
DEFAULTS = {
    "mode": "projectm", "collection": "presets_projectM", "preset": "",
    "locked": False, "duration": 38, "transition": 4, "quality": "media",
}
LABELS = {
    "presets_bltc201": "BLTC", "presets_eyetune": "Eyetune",
    "presets_milkdrop": "MilkDrop", "presets_milkdrop_104": "MilkDrop 1.04",
    "presets_milkdrop_200": "MilkDrop 2.00", "presets_mischa_collection": "Mischa",
    "presets_projectM": "projectM", "presets_stock": "Stock",
    "presets_tryptonaut": "Tryptonaut", "presets_yin": "Yin",
}


class Preferences:
    def __init__(self, path):
        self.path = path
        self.lock = threading.Lock()
        self.catalog = {
            directory.name: tuple(sorted(
                (preset.name for preset in directory.iterdir()
                 if preset.suffix.lower() in (".milk", ".prjm") and preset.is_file()),
                key=str.casefold,
            ))
            for directory in sorted(PRESET_ROOT.glob("presets_*")) if directory.is_dir()
        }
        self.catalog = {name: presets for name, presets in self.catalog.items() if presets}
        self.settings = DEFAULTS.copy()
        self.current = ""
        self.revision = 0
        if self.catalog and self.settings["collection"] not in self.catalog:
            self.settings["collection"] = next(iter(self.catalog))
        try:
            stored = json.loads(path.read_text())
            self.settings.update(self.validated(stored))
        except (OSError, ValueError):
            pass

    def validated(self, changes):
        if not isinstance(changes, dict) or set(changes) - DEFAULTS.keys():
            raise ValueError("Ajustes desconocidos")
        result = self.settings | changes
        if any(not isinstance(result[key], str) for key in ("mode", "collection", "preset", "quality")):
            raise ValueError("Configuración desconocida")
        if result["mode"] not in ("projectm", "cover"):
            raise ValueError("Modo desconocido")
        if result["collection"] not in self.catalog:
            raise ValueError("Colección desconocida")
        if result["preset"] and result["preset"] not in self.catalog[result["collection"]]:
            raise ValueError("Preset desconocido")
        if result["quality"] not in QUALITIES or type(result["locked"]) is not bool:
            raise ValueError("Configuración desconocida")
        if type(result["duration"]) is not int or not 10 <= result["duration"] <= 120:
            raise ValueError("La duración debe estar entre 10 y 120 segundos")
        if type(result["transition"]) is not int or not 0 <= result["transition"] <= 12:
            raise ValueError("La transición debe estar entre 0 y 12 segundos")
        return result

    def view(self):
        with self.lock:
            return self.settings | {
                "current": self.current,
                "collections": [{"id": name, "label": LABELS.get(name, name), "count": len(presets)}
                                for name, presets in self.catalog.items()],
                "presets": self.catalog.get(self.settings["collection"], ()),
            }

    def apply(self, action):
        if not isinstance(action, dict):
            raise ValueError("Acción inválida")
        with self.lock:
            changes = action.copy()
            next_preset = changes.pop("next", False)
            if type(next_preset) is not bool:
                raise ValueError("Acción inválida")
            collection = changes.get("collection", self.settings["collection"])
            if not isinstance(collection, str):
                raise ValueError("Colección desconocida")
            if collection != self.settings["collection"]:
                changes.setdefault("preset", "")
            if next_preset:
                available = self.catalog.get(collection, ())
                candidates = [preset for preset in available if preset != self.current]
                changes["preset"] = random.choice(candidates or available) if available else ""
            elif changes.get("locked") is True and "preset" not in changes:
                if self.current in self.catalog.get(collection, ()):
                    changes["preset"] = self.current
                elif self.settings["preset"]:
                    changes["preset"] = self.settings["preset"]
                else:
                    raise ValueError("Espera a que projectM elija un preset")
            revised = self.validated(changes)
            restart = any(revised[key] != self.settings[key] for key in revised if key != "mode")
            self.path.with_suffix(".tmp").write_text(json.dumps(revised, ensure_ascii=False))
            self.path.with_suffix(".tmp").replace(self.path)
            if "preset" in changes:
                self.current = revised["preset"]
            self.settings = revised
            if restart:
                self.revision += 1

    def render_environment(self):
        with self.lock:
            settings = self.settings
            width, height = QUALITIES[settings["quality"]]
            preset = settings["preset"] if settings["locked"] or not self.current else self.current
            return self.revision, {
                "NUCLEAR_PROJECTM_COLLECTION": str(PRESET_ROOT / settings["collection"]),
                "NUCLEAR_PROJECTM_PRESET": preset,
                "NUCLEAR_PROJECTM_LOCK": "1" if settings["locked"] else "0",
                "NUCLEAR_PROJECTM_WIDTH": str(width),
                "NUCLEAR_PROJECTM_HEIGHT": str(height),
                "NUCLEAR_PROJECTM_DURATION": str(settings["duration"]),
                "NUCLEAR_PROJECTM_TRANSITION": str(settings["transition"]),
            }

    def as_revision(self):
        with self.lock:
            return self.revision

    def report(self, revision, preset):
        with self.lock:
            if revision == self.revision and preset in self.catalog.get(self.settings["collection"], ()):
                self.current = preset
