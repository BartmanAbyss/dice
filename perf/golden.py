"""Frame times of the "golden game", a Monaco GP game that is always the same.

  python perf/golden.py measure "name of this build" [--exe path] [--runs 3]
  python perf/golden.py page

measure plays the game a few times, keeps the fastest time of each frame (other programs can only make a frame slower)
in perf/golden/, checks that the game itself is still the same, and updates the page. page only updates perf/golden.html.
Close other programs and don't use the computer while it is measuring.

Builds can be measured on several PCs, the page shows the processor of each.

The game: all zones, two accidents on the bridge, game over, and the search for the best 5 scores after it.
"""
import argparse, base64, csv, datetime, io, json, os, platform, re, subprocess, sys, tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
DATA = HERE / "golden"
GAME = DATA / "game.json"  # same for all builds: score, zone and pictures

ARGS = ["monacogp", "-window", "-defaults", "-headless", "115000",
        "-connect", "B77.IC14,13=VCC",    # no accidents with other cars
        "-connect", "B77.IC20,4=VS512",   # 8.6 s for 10 units of time, so extended play starts after 77 s
        "-key", "300-450:5", "-key", "1500-200000:Up", "-key", "1600-1700:Space", "-key", "1500-2150:Left",
        "-key", "70000-70350:Left",       # to the middle of the road, for the bridge
        "-key", "109000-125000:Left"]     # and off it

DIGITS = [("7F", (3, 5, 6, 7)), ("7F", (13, 11, 10, 9)), ("8F", (3, 5, 6, 7)), ("8F", (13, 11, 10, 9))]
ZONES = {"B78.IC31,5": "Slippery", "B78.IC31,9": "Tunnel", "B78.IC40,5": "Rough road", "B78.IC25,5": "Bridge"}


def run(exe, *extra):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy")
    flags = subprocess.HIGH_PRIORITY_CLASS if os.name == "nt" else 0
    subprocess.run([str(exe), *ARGS, *map(str, extra)], cwd=ROOT, env=env, check=True, creationflags=flags)


def read_csv(path):
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def play(exe, tmp, pictures):
    """What happens in the game. Not used for the times, because recording the signals takes time, too."""
    probes = [f"B97.{chip},{pin}" for chip, pins in DIGITS for pin in pins] + ["GAME", "EXTEND", *ZONES]
    extra = [a for p in probes for a in ("-probe", p)] + ["-frames", tmp / "game.csv"]
    if pictures:
        extra += ["-interval", 1000, "-screenshot", tmp / "p.bmp"]
    run(exe, *extra)

    scores, zones = [], []
    for r in read_csv(tmp / "game.csv"):
        on = lambda name: r[name] == "1"
        scores.append(sum(sum(on(f"B97.{c},{p}") << i for i, p in enumerate(pins)) * 10**n for n, (c, pins) in enumerate(DIGITS)))
        zone = next((name for p, name in ZONES.items() if on(p)), "Normal road") if on("GAME") else "No game"
        zones.append(zone + (", extended" if on("GAME") and on("EXTEND") else ""))
    game = {"score": scores, "zones": []}
    for i, z in enumerate(zones):
        if not game["zones"] or game["zones"][-1][1] != z:
            game["zones"].append([i, z])

    if pictures:
        from PIL import Image
        game["pictures"] = []
        for f in sorted(tmp.glob("p_*.bmp")):
            image = Image.open(f).convert("RGB")
            w, h = image.size
            image = image.crop(((w - h * 3 // 4) // 2, 0, (w + h * 3 // 4) // 2, h)).resize((120, 160), Image.LANCZOS)
            out = io.BytesIO()
            image.save(out, "JPEG", quality=70)
            game["pictures"].append(base64.b64encode(out.getvalue()).decode())
    return game


def measure(args):
    DATA.mkdir(exist_ok=True)
    exe = Path(args.exe).resolve()
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        print("Playing the golden game to check it ...", flush=True)
        game = play(exe, tmp, not GAME.exists())
        if GAME.exists():
            old = json.loads(GAME.read_text())
            if game["score"] != old["score"] or game["zones"] != old["zones"]:
                if len(game["score"]) != len(old["score"]):
                    sys.exit(f"ERROR: this game has {len(game['score'])} frames instead of {len(old['score'])}, so the builds can't be compared. "
                             "If that is intended, delete perf/golden and measure all builds again.")
                first = next((i for i, (a, b) in enumerate(zip(game["score"], old["score"])) if a != b), None)
                print(f"WARNING: this build plays a different game (score differs from frame {first}). "
                      "If that is intended, delete perf/golden and measure all builds again.")
                if not args.force:
                    sys.exit(1)
        else:
            GAME.write_text(json.dumps(game, separators=(",", ":")))

        best = None
        totals = []
        for n in range(args.runs):
            run(exe, "-frames", tmp / "t.csv")
            ms = [float(r["frame_ms"]) for r in read_csv(tmp / "t.csv")]
            totals.append(round(sum(ms) / 1000, 2))
            print(f"Run {n + 1}: {totals[-1]} s, average {sum(ms) / len(ms):.2f} ms", flush=True)
            best = ms if best is None else [min(a, b) for a, b in zip(best, ms)]

    save(args.name, best, totals, cpu_name(), *version())


def version():
    """Commit, and if there are changes"""
    def git(*a):
        try:
            return subprocess.run(["git", *a], cwd=ROOT, capture_output=True, text=True).stdout.strip()
        except FileNotFoundError:
            return ""
    return git("rev-parse", "--short", "HEAD"), bool(git("status", "--porcelain", "--", "*.cpp", "*.h"))


def save(name, best, totals, cpu, commit, changed):
    now = datetime.datetime.now()
    result = {"name": name, "date": now.strftime("%Y-%m-%d %H:%M"), "commit": commit, "changed": changed, "cpu": cpu, "runs": totals,
              "ms": [round(x, 2) for x in best]}
    file = DATA / f"{now:%Y%m%d-%H%M%S}-{re.sub(r'[^a-z0-9]+', '-', name.lower()).strip('-')}.json"
    file.write_text(json.dumps(result, separators=(",", ":")))
    print(f"Average {sum(best) / len(best):.2f} ms, slowest {max(best[10:]):.1f} ms -> {file.relative_to(ROOT)}")
    page(None)


def cpu_name():
    if os.name == "nt":
        import winreg
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"HARDWARE\DESCRIPTION\System\CentralProcessor\0") as key:
            return winreg.QueryValueEx(key, "ProcessorNameString")[0].strip()
    return platform.processor()


def page(args):
    builds = [json.loads(f.read_text()) for f in sorted(DATA.glob("2*.json"))]
    data = json.dumps({"game": json.loads(GAME.read_text()), "builds": builds}, separators=(",", ":")).replace("</", "<\\/")
    out = HERE / "golden.html"
    out.write_text((HERE / "golden_template.html").read_text(encoding="utf-8").replace("/*DATA*/null", data), encoding="utf-8")
    print(f"{out.relative_to(ROOT)}: {len(builds)} build(s)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(required=True)
    m = commands.add_parser("measure")
    m.add_argument("name")
    m.add_argument("--exe", default=ROOT / "build/dice.x64_Release/dice.exe")
    m.add_argument("--runs", type=int, default=3)
    m.add_argument("--force", action="store_true", help="also save it if the game is different")
    m.set_defaults(function=measure)
    commands.add_parser("page").set_defaults(function=page)
    a = parser.parse_args()
    a.function(a)
