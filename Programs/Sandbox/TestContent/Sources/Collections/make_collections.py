#!/usr/bin/env python3
"""파라미터 컬렉션을 읽는 시험 머티리얼을 만든다(Docs/Design/MaterialSystem 9.9절, Sandbox 장면 PC).

이 폴더에 머티리얼 소스(M_Collection*.rmaterial)와 임포트 명령(import_collections.sh)을 쓴다. 출력은 byte까지
늘 같다(id는 이름에서 uuid5로 정한다). 기준은 같은 값을 상수로 적은 머티리얼이다: 표면은
M_PrimitiveDataReference, Volume은 M_VolumeConstant, 광원 함수는 M_LightFunctionConstant, 후처리는 M_PostScale.
컬렉션의 파라미터 id와 기본값은 Programs/Sandbox/Private/MaterialSceneCollections.cpp와 같아야 한다.

사용: python Programs/Sandbox/TestContent/Sources/Collections/make_collections.py
      bash Programs/Sandbox/TestContent/Sources/Collections/import_collections.sh
"""
import os
import sys
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", "..", "..", ".."))
sys.path.insert(0, os.path.join(REPO, "Tools", "Material"))

from material_graph import MaterialGraph, write_text

# 에셋과 노드의 id는 모두 이 공간의 uuid5다.
ID_NAMESPACE = uuid.UUID("5e0c7f4a-83d1-4b6e-9a27-c1f0d2b86e95")
GAME_ROOT = "/Game/Collections"
CONTENT_ROOT = "Programs/Sandbox/TestContent"

# 컬렉션과 파라미터다: (이름, id, 기본값). 머티리얼은 Tint와 Lift만 읽는다. 나머지는 -300이라 칸이
# 어긋나면 그림이 크게 달라진다. scalar가 먼저 네 개씩 한 칸에 들고 vector가 뒤에 온다. Tint는 셋째
# 칸, Lift는 첫 칸의 둘째 성분이다.
UNUSED = -300.0
COLLECTIONS = {
    "PC_Tint": {
        "scalars": [("SpareScalar", "00000000-0000-9c40-0001-000000000001", UNUSED)],
        "vectors": [("SpareVector", "00000000-0000-9c40-0001-000000000002",
                     (UNUSED, UNUSED, UNUSED, UNUSED)),
                    ("Tint", "00000000-0000-9c40-0001-000000000003", (0.7, 0.4, 0.2, 1.0))],
    },
    "PC_Motion": {
        "scalars": [("SpareScalar", "00000000-0000-9c40-0002-000000000001", UNUSED),
                    ("Lift", "00000000-0000-9c40-0002-000000000002", 15.0)],
        "vectors": [],
    },
}


def test_id(*parts):
    return str(uuid.uuid5(ID_NAMESPACE, ":".join(str(part) for part in parts)))


class CollectionGraph(MaterialGraph):
    def __init__(self, name):
        super().__init__(name, test_id)

    def collection(self, collection, parameter):
        values = COLLECTIONS[collection]["scalars"] + COLLECTIONS[collection]["vectors"]
        parameter_id = next(row[1] for row in values if row[0] == parameter)
        return self.op("Material.ParameterCollectionValue", "ParameterCollectionValueProperties",
                       {"collection": {"assetId": test_id("asset", collection),
                                       "expectedClass": "ParameterCollection"},
                        "parameterName": parameter, "parameterId": parameter_id})

    def tint(self):
        return self.mask(self.collection("PC_Tint", "Tint"), "rgb")

    def lift(self):
        return self.collection("PC_Motion", "Lift")

    def domain_surface(self, node_type, props_type=None, value=None, **inputs):
        self.out(Surface=self.op(node_type, props_type, value, **inputs))


def surface(g):
    g.surface("DefaultLit", BaseColor=g.tint(), Metallic=0.0, Roughness=0.6)
    g.out(WorldPositionOffset=g.mul((0.0, 0.0, 1.0), g.lift()))
    return ("DefaultLit, base color = PC_Tint.Tint, world position offset = PC_Motion.Lift cm up.",
            {"usage.vertexInputs": "StaticMesh,SkinnedMesh,SplineMesh,Terrain,Polyte"})


def volume(g):
    g.domain_surface("Material.SurfaceVolumetricFogCloud", "SurfaceVolumetricFogCloudProperties",
                     {"emissiveOnly": False}, Albedo=g.tint(), Extinction=g.lift(),
                     EmissiveColor=(0.002, 0.0, 0.0))
    return ("M_VolumeConstant with the albedo from PC_Tint.Tint and the extinction per cm from "
            "PC_Motion.Lift.",
            {"usage.vertexInputs": None, "traits.domain": "Volume", "traits.blendMode": "Additive"})


def light_function(g):
    g.domain_surface("Material.SurfaceLightFunction", Color=g.tint())
    return ("LightFunction, Color = PC_Tint.Tint.",
            {"usage.vertexInputs": None, "traits.domain": "LightFunction"})


def post_process(g):
    color = g.add("Material.SceneTexture", "SceneTextureProperties",
                  {"sceneTextureId": "PostProcessInput0", "filtered": False})["Color"]
    g.domain_surface("Material.SurfacePostProcess", Color=g.mul(g.mask(color, "rgb"), g.tint()))
    return ("PostProcess, before bloom, color = PostProcessInput0 * PC_Tint.Tint.",
            {"usage.vertexInputs": None, "traits.domain": "PostProcess",
             "traits.postProcess.location": "SceneColorBeforeBloom"})


MATERIALS = {
    "M_CollectionSurface": surface,
    "M_CollectionVolume": volume,
    "M_CollectionLightFunction": light_function,
    "M_CollectionPostProcess": post_process,
}


def collection_arguments(collection):
    arguments = []
    for index, (name, parameter_id, value) in enumerate(collection["scalars"]):
        key = f"scalars[{index}]"
        arguments += [f"{key}={{}}", f"{key}.id={parameter_id}", f"{key}.name={name}",
                      f"{key}.defaultValue={value:g}"]
    for index, (name, parameter_id, value) in enumerate(collection["vectors"]):
        key = f"vectors[{index}]"
        arguments += [f"{key}={{}}", f"{key}.id={parameter_id}", f"{key}.name={name}"]
        arguments += [f"{key}.defaultValue.{channel}={part:g}"
                      for channel, part in zip("rgba", value)]
    return " ".join(f"'{argument}'" for argument in arguments)


def import_script():
    lines = [
        "#!/usr/bin/env bash",
        "# Import commands generated by make_collections.py (do not edit). Run from anywhere: it uses",
        "# RocksCommandlet from the repository root to delete and rebuild Content/Collections. The ids",
        "# of the collections, their parameters and the materials are fixed. The collections come",
        "# first because the material import opens them.",
        "set -euo pipefail",
        'here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"',
        'repo="$(cd "$here/../../../../.." && pwd)"',
        'cd "$repo"',
        'tool="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe}"',
        f"project={CONTENT_ROOT}",
        f"src={CONTENT_ROOT}/Sources/Collections",
        'run() { MSYS_NO_PATHCONV=1 "$tool" "$@" --project="$project"; }',
        'rm -rf "$project/Content/Collections"',
    ]
    for name, collection in COLLECTIONS.items():
        lines.append(f"run asset-new ParameterCollection {GAME_ROOT}/{name} "
                     f"--asset-id={test_id('asset', name)} {collection_arguments(collection)}")
    for name in MATERIALS:
        lines.append(f'run asset-import {GAME_ROOT}/{name} "$src/{name}.rmaterial" '
                     f"--asset-id={test_id('asset', name)}")
    return "\n".join(lines) + "\n"


def main():
    for name, build in MATERIALS.items():
        graph = CollectionGraph(name)
        comment, properties = build(graph)
        write_text(os.path.join(HERE, f"{name}.rmaterial"),
                   graph.document("Parameter collection test (make_collections.py): " + comment,
                                  properties))
    write_text(os.path.join(HERE, "import_collections.sh"), import_script())


if __name__ == "__main__":
    main()
