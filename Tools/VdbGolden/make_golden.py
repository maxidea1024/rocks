"""Builds and runs the OpenVDB golden file generator (Docs/Design/Renderer section 48.11, stage SVT5a).

Usage: python make_golden.py <Unreal Engine 5.8 install> [--vcvars <vcvarsall.bat>] [--work <directory>]
                             [--only golden|scene]

The generator links the official OpenVDB 13.0.0 library that an installed Unreal Engine 5.8 ships (Windows only) and writes
Engine/Source/Developer/VdbCodec/Tests/Fixtures/*.gz: VDB files of the official writer and the values the official reader
returns for them. It also writes Programs/Sandbox/TestContent/Sources/Volumes/SceneBlocks_*.vdb, the source files of the sparse
volume scene self-test (Docs/Design/MaterialSystem section 6.14, item 11). --only limits the run to one of the two sets.
The library is only used here; Rocks itself does not link it.
"""

import argparse
import gzip
import os
import pathlib
import shutil
import subprocess
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
FIXTURES = HERE.parent.parent / "Engine/Source/Developer/VdbCodec/Tests/Fixtures"
SCENE_SOURCES = HERE.parent.parent / "Programs/Sandbox/TestContent/Sources/Volumes"
DEFAULT_VCVARS = r"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat"
LIBRARY_FOLDER = "VS2015/x64/lib"


def build(engine: pathlib.Path, vcvars: str, work: pathlib.Path) -> pathlib.Path:
    third_party = engine / "Engine/Source/ThirdParty"
    openvdb = third_party / "OpenVDB/Deploy/openvdb-13.0.0"
    tbb = third_party / "Intel/TBB/Deploy/oneTBB-2022.3.0"
    boost = third_party / "Boost/Deploy/boost-1.88.0"
    libraries = [
        openvdb / LIBRARY_FOLDER / "libopenvdb.lib",
        tbb / LIBRARY_FOLDER / "tbb12.lib",
        third_party / "Blosc/Deploy/c-blosc-1.21.0" / LIBRARY_FOLDER / "libblosc.lib",
        third_party / "zlib/1.3/lib/Win64/Release/zlibstatic.lib",
    ]
    program = work / "VdbGoldenFiles.exe"
    includes = " ".join(f'/I"{folder / "include"}"' for folder in (openvdb, tbb, boost))
    inputs = " ".join(f'"{library}"' for library in libraries)
    script = work / "build.bat"
    script.write_text(
        f'@call "{vcvars}" x64 >nul\r\n'
        "cl /nologo /std:c++20 /Od /EHsc /MD /GR /bigobj /W0 /DOPENVDB_STATICLIB /DNOMINMAX /D_USE_MATH_DEFINES "
        f'{includes} "{HERE / "VdbGoldenFiles.cpp"}" /Fo"{work}\\\\" /Fe"{program}" '
        f'/link /LIBPATH:"{boost / LIBRARY_FOLDER}" {inputs}\r\n',
        newline="",
    )
    subprocess.run(["cmd", "/c", str(script)], check=True)
    shutil.copyfile(tbb / "VS2015/x64/bin/tbb12.dll", work / "tbb12.dll")
    return program


def write_golden(program: pathlib.Path, output: pathlib.Path) -> None:
    subprocess.run([str(program), str(output)], check=True)
    FIXTURES.mkdir(parents=True, exist_ok=True)
    for name in sorted(os.listdir(output)):
        if name.endswith((".vdb", ".golden")):
            packed = gzip.compress((output / name).read_bytes(), compresslevel=9, mtime=0)
            (FIXTURES / f"{name}.gz").write_bytes(packed)


def write_scene(program: pathlib.Path, output: pathlib.Path) -> None:
    subprocess.run([str(program), str(output), "scene"], check=True)
    SCENE_SOURCES.mkdir(parents=True, exist_ok=True)
    for file in sorted(output.glob("SceneBlocks_*.vdb")):
        shutil.copyfile(file, SCENE_SOURCES / file.name)


SETS = {"golden": write_golden, "scene": write_scene}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("engine", type=pathlib.Path)
    parser.add_argument("--vcvars", default=DEFAULT_VCVARS)
    parser.add_argument("--work", type=pathlib.Path)
    parser.add_argument("--only", choices=sorted(SETS))
    options = parser.parse_args()
    work = options.work or pathlib.Path(tempfile.mkdtemp(prefix="rocks-vdb-golden-"))
    work.mkdir(parents=True, exist_ok=True)
    program = build(options.engine, options.vcvars, work)
    for name, write in SETS.items():
        if options.only in (None, name):
            output = work / name
            output.mkdir(exist_ok=True)
            write(program, output)


if __name__ == "__main__":
    main()
