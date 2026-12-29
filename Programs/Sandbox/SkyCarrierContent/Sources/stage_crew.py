"""The three deck hands that send off the fighter of the starboard catapult.

Design: Docs/Design/SkyCarrierDemo.ko.md, "deck crew and catapult launch". Imported, this file is the table of their
places. Run, it makes Export/SK_CarrierCrew.glb and Textures/T_Crew*.png with the scripts of Crew/:

    python stage_crew.py --blender=<blender.exe> --body=<human_base_meshes_bundle.blend> --work=<folder> [--from=<stage>] [--until=<stage>]

The body underneath is "body_male_realistic" of the Human Base Meshes bundle v1.4.1 by the Blender Studio (Dan Ulrich and
others), public domain (CC0): https://www.blender.org/download/demo-files/#assets. The sheet of cloth is computed for every
frame, which takes most of an hour on six cores; the folder keeps what every stage wrote, so --from resumes at a stage.
"""

import argparse
import os
import pathlib
import subprocess
import sys
import time

# Engine carrier space: metres, +X the bow, +Y starboard; yaw in degrees; height scale. The clips face +Y at yaw 0.
# The order is the order of the roles: shooter (looks at the bow), director (looks at the cockpit), final checker (looks at the fighter).
SPOTS = [(14.5, 2.6, -90.0, 0.985), (21.5, 2.2, 50.0, 1.02), (2.7, 3.3, 0.0, 1.0)]

# The fighter of stage_fighter.PARKED that the catapult launches.
CATAPULT_FIGHTER = 1

HERE = pathlib.Path(__file__).resolve().parent
ROLES = ("shooter", "director", "checker")
SHEETS = {"Cloth": 4096, "Gear": 2048}
PASSES = ("orm", "normal", *ROLES)
# A close knit that stays within 12 mm of the skin, with 50 mm more under the arms (SkyCarrierDemo, "shirt").
KNIT = ("warm=30", "tag=_knit", "it=30", "girth=-.02", "gleash=.05", "leash=.012")
HELPERS = 300


def stages(work):
    """Name, and the steps that may run side by side: a step is (blend file or None for plain Python, script, arguments)."""
    knit = lambda role: [f"drape_{role}_{first}_knit.npz" for first in (0, 930)]
    yield "marks", [(None, "marks", [])]
    # The folds of a half bent pose are carried back to the pose the clothes are cut in, so body and rig run twice.
    yield "body", [("", "body", [])]
    yield "rig", [("", "rig", [])]
    yield "settle", [("crew6r.blend", "settle", [garment]) for garment in ("Trousers", "Jersey")]
    yield "folds", [("", "body", [])]
    yield "rig-folds", [("", "rig", [])]
    yield "perform", [("crew6r.blend", "perform", [])]
    yield "poses", [("crew6a.blend", "poses", []), ("crew6a.blend", "sheet", ["12.5"]), ("crew6a.blend", "unwrap", ["."])]
    yield "cloth", [("crew6a.blend", "cloth", [role, *span, *KNIT]) for role in ROLES for span in (("0", "31"), ("31", "62.0333"))]
    yield "helpers", [(None, "helpers", ["ssdr_knit.npz", str(HELPERS), "5", *(f for role in sorted(ROLES) for f in knit(role))])]
    yield "follow", [(None, "follow", ["ssdr_knit.npz", role, *knit(role)]) for role in ROLES]
    yield "recut", [("crew7.blend", "recut", ["ssdr_knit.npz"])]
    yield "vest", [("crew7b.blend", "vest", [])]
    yield "paint", [("crew7c.blend", "paint", [sheet, str(size), *part]) for sheet, size in SHEETS.items() for part in (PASSES[:2], PASSES[2:])]
    yield "sheets", [(None, "sheets", [sheet, part]) for sheet in SHEETS for part in PASSES]
    yield "read-vest", [("crew7c.blend", "panel", ["read"])]
    yield "hug", [(None, "hug", [])]
    yield "panel", [("crew7c.blend", "panel", ["write"])]
    yield "join", [("crew7d.blend", "join", [])]
    yield "export", [("crew8.blend", "export", [str(HERE / "Export/SK_CarrierCrew.glb")])]


def main():
    options = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    for name in ("blender", "body", "work"):
        options.add_argument(f"--{name}", required=True, type=pathlib.Path)
    options.add_argument("--from", dest="first", default="marks")
    options.add_argument("--until", dest="last", default="export")
    options.add_argument("--jobs", type=int, default=6, help="programs side by side; a Blender takes up to 2.5 GB")
    options = options.parse_args()
    work = options.work.resolve()
    (work / "tex").mkdir(parents=True, exist_ok=True)
    plan = list(stages(work))
    names = [name for name, _ in plan]
    for name in (options.first, options.last):
        if name not in names:
            sys.exit(f"stage_crew.py: no stage '{name}'; the stages are {', '.join(names)}")
    environment = dict(os.environ, CREW_WORK=work.as_posix(), CREW_BODY=options.body.resolve().as_posix(), OMP_NUM_THREADS="1", OPENBLAS_NUM_THREADS="1",
                       POSES="110", PYTHONDONTWRITEBYTECODE="1")
    for name, steps in plan[names.index(options.first):names.index(options.last) + 1]:
        if name in ("body", "settle"):
            for old in work.glob("sim6*.npz"):              # the folds of an earlier run
                old.unlink()
        runs = []
        failed = None
        for i, (blend, script, arguments) in enumerate(steps):
            path = str(HERE / f"Crew/{script}.py")
            if blend is None:
                command = [sys.executable, "-X", "utf8", path, *arguments]
            else:
                threads = "1" if name == "cloth" else "4"
                command = [str(options.blender), "-b", "--factory-startup", "--disable-autoexec", "-t", threads, *([blend] if blend else []),
                           "--python-exit-code", "1", "-P", path, "--", *arguments]
            while len([run for _, run in runs if run.poll() is None]) >= max(options.jobs, 1):
                time.sleep(0.5)
            log = work / f"log_{name}_{i}.txt"
            runs.append((log, subprocess.Popen(command, cwd=work, env=environment, stdout=log.open("wb"), stderr=subprocess.STDOUT)))
        for log, run in runs:
            if run.wait() and failed is None:
                failed = f"stage_crew.py: {name} failed ({run.returncode}); see {log}"
        if failed:
            sys.exit(failed)
        print(name, "done", flush=True)


if __name__ == "__main__":
    main()
