"""로컬에서 생성한 GLB와 독립 콘텐츠 프로젝트로 Windows 렌더러용 패키지를 만든다."""

import argparse
import subprocess
from pathlib import Path

project = Path(__file__).resolve().parents[1] / "Station"


def cook(commandlet, citadel=False):
    def run(*args):
        subprocess.run([str(commandlet), *args, f"--project={project}"], cwd=project, check=True)

    content = project / "Content" / "Breakwater"
    content.mkdir(parents=True, exist_ok=True)
    assets = (
        "GiRoom",
        "Shell",
        "Deck",
        "Collar",
        "ShutterWest",
        "ShutterWestMiddle",
        "ShutterWestOuter",
        "ShutterEast",
        "ShutterMiddle",
        "ShutterOuter",
        "Gantry",
        "Console",
        "Causeway",
        "Headland",
        "Atlantic",
    )
    if citadel:
        from ground_marks import import_marks

        assets = ("Citadel", "Wilds", "Vault")
    sources = [project / "Sources" / f"SM_{part}.glb" for part in assets]
    sources.append(project / "Sources" / ("SK_Ashwing.glb" if citadel else "SK_Keeper.glb"))
    for path in sources:
        if not path.is_file():
            raise FileNotFoundError(path)
    for path in sources:
        asset = "/Game/Breakwater/" + path.stem
        if (content / (path.stem + ".rasset")).is_file():
            run("asset-reimport", asset)
        else:
            options = ["--importer=gltf_skeletal_mesh"] if path.stem.startswith("SK_") else []
            run("asset-import", asset, str(path), *options)
    if citadel:
        import_marks(commandlet, project)
    run("asset-cook", "--profile=Windows")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("commandlet", type=Path)
    parser.add_argument("--citadel", action="store_true")
    args = parser.parse_args()
    cook(args.commandlet.resolve(strict=True), args.citadel)
