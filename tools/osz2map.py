#!/usr/bin/env python3
"""Convertit une map osu!mania 4K (.osz) en map ReVA.

Usage : osz2map.py fichier.osz dossier_sortie [difficulte]
Écrit <dossier>/map.json et l'audio à côté. Colonnes : gauche, bas, haut, droite.
"""
import json
import os
import sys
import zipfile

COLUMN_TO_DIR = [2, 1, 0, 3]  # 0=up 1=down 2=left 3=right


def parse(text):
    sections, cur = {}, None
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("[") and line.endswith("]"):
            cur = sections.setdefault(line[1:-1], [])
        elif cur is not None and line and not line.startswith("//"):
            cur.append(line)
    return sections


def value(sections, section, key, default=""):
    for line in sections.get(section, []):
        k, _, v = line.partition(":")
        if k.strip() == key:
            return v.strip()
    return default


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    z = zipfile.ZipFile(sys.argv[1])
    wanted = sys.argv[3] if len(sys.argv) > 3 else None
    maps = []
    for name in z.namelist():
        if name.lower().endswith(".osu"):
            s = parse(z.read(name).decode("utf-8-sig"))
            if value(s, "General", "Mode") == "3" and s.get("HitObjects"):
                maps.append(s)
    if wanted:
        maps = [s for s in maps if value(s, "Metadata", "Version") == wanted]
    if len(maps) != 1:
        sys.exit("Une difficulte mania attendue, trouvees : %s"
                 % [value(s, "Metadata", "Version") for s in maps])
    s = maps[0]
    if float(value(s, "Difficulty", "CircleSize")) != 4:
        sys.exit("Map 4K attendue.")

    notes = []
    for line in s["HitObjects"]:
        f = line.split(",")
        note = {"t": int(f[2]), "dir": COLUMN_TO_DIR[min(3, int(f[0]) * 4 // 512)]}
        if int(f[3]) & 128:
            note["end"] = int(f[5].split(":")[0])
        notes.append(note)
    notes.sort(key=lambda n: n["t"])

    out = sys.argv[2]
    os.makedirs(out, exist_ok=True)
    audio = value(s, "General", "AudioFilename")
    audio_out = "audio" + os.path.splitext(audio)[1]  # nom fixe : jamais hors du dossier
    with open(os.path.join(out, audio_out), "wb") as f:
        f.write(z.read(audio))

    beats = [float(l.split(",")[1]) for l in s.get("TimingPoints", [])]
    bpm = next((60000 / b for b in beats if b > 0), 120.0)
    with open(os.path.join(out, "map.json"), "w") as f:
        f.write('{\n  "title": %s,\n  "approach_s": 1.5,\n  "bpm": %g,\n  "audio": %s,\n  "notes": [\n'
                % (json.dumps("%s - %s" % (value(s, "Metadata", "Artist"), value(s, "Metadata", "Title"))),
                   round(bpm, 3), json.dumps(audio_out)))
        f.write(",\n".join("    " + json.dumps(n) for n in notes))
        f.write("\n  ]\n}\n")
    print("%d notes, %d holds, %.1f bpm -> %s"
          % (len(notes), sum("end" in n for n in notes), bpm, out))


if __name__ == "__main__":
    main()
