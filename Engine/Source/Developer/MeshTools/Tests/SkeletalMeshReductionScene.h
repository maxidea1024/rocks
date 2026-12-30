#pragma once

#include "SkeletalMeshCookScene.h"

#include <Core/Math/MathUtility.h>

// 줄여 만드는 스킨 LOD의 시험이 함께 쓰는 장면이다: LOD 0만 판 원본을 갖고, 뒤 LOD는 앞 LOD를
// 줄인다.
//
// 사용 예:
//   CookScene scene;
//   REQUIRE(scene.ready && MakeReduced(scene, 1));
namespace rocks::test::skeletal_mesh_reduction_test {

using namespace rocks::skinned_mesh_test;
using rocks::test::skeletal_mesh_cook_test::CookScene;
using rocks::test::skeletal_mesh_cook_test::TestBones;

inline constexpr uint32 SheetCells = 16;
inline constexpr uint32 SheetSections = 2;
inline constexpr uint32 SheetBones = 4;
inline constexpr uint32 SheetTriangles = SheetCells * SheetCells * 2;
inline constexpr float SheetSize = 100.0f;
inline constexpr float SmileHeight = 5.0f;

// 100 × 100cm 물결 판이다. 아래 절반이 섹션 0, 위 절반이 섹션 1이고, 왼쪽에서 오른쪽으로 본 넷에
// 차례로 붙는다(열마다 본 하나). morph Smile은 모든 정점을 든다. swapped면 섹션 둘의 번호가 반대다.
inline bool BuildSheet(MeshSource& mesh, uint32 cells, bool swapped = false) noexcept {
    const uint32 side = cells + 1;
    const float step = SheetSize / static_cast<float>(cells);
    Array<Vec3> positions(mesh.GetAllocator());
    Array<uint32> corners(mesh.GetAllocator());
    Array<PolygonSpec> polygons(mesh.GetAllocator());
    if (!corners.TryResize(usize{cells} * cells * 4)) {
        return false;
    }

    for (uint32 y = 0; y < side; ++y) {
        for (uint32 x = 0; x < side; ++x) {
            const float height = 0.3f * static_cast<float>((x * 7 + y * 13) % 5);
            if (!positions.TryPushBack(
                    Vec3(step * static_cast<float>(x), step * static_cast<float>(y), height))) {
                return false;
            }
        }
    }

    for (uint32 y = 0; y < cells; ++y) {
        for (uint32 x = 0; x < cells; ++x) {
            uint32* quad = corners.Data() + usize{y * cells + x} * 4;
            quad[0] = y * side + x;
            quad[1] = y * side + x + 1;
            quad[2] = (y + 1) * side + x + 1;
            quad[3] = (y + 1) * side + x;
            const uint32 half = y * SheetSections / cells;
            const uint32 section = swapped ? SheetSections - 1 - half : half;
            if (!polygons.TryPushBack(PolygonSpec{Span<const uint32>(quad, 4), section})) {
                return false;
            }
        }
    }

    if (!BuildPolygonMesh(mesh, positions.View(), polygons.View(), SheetSections, true)) {
        return false;
    }

    const uint32 weights = AddWeights(mesh, MeshAttributeName::SkinWeights);
    const uint32 smile = AddSparse(mesh, MeshElement::Vertex, "Morph-Smile");
    if (weights == MeshNoAttribute || smile == MeshNoAttribute) {
        return false;
    }

    for (uint32 vertex = 0; vertex < positions.Size(); ++vertex) {
        const uint32 bone = math::Min((vertex % side) * SheetBones / cells, SheetBones - 1);
        const BoneInfluence influence{static_cast<uint16>(bone), BoneWeightTotal};
        if (!SetWeights(mesh, weights, vertex, Span<const BoneInfluence>(&influence, 1)) ||
            !mesh.SetSparseValue(smile, vertex, Vec3(0.0f, 0.0f, SmileHeight))) {
            return false;
        }
    }

    return true;
}

inline bool StoreSheet(CookScene& scene, SkeletalMeshSourceLod& lod, uint32 cells) noexcept {
    MeshSource sheet(scene.allocator);
    lod.hasSource = true;
    return BuildSheet(sheet, cells) && sheet.Store(scene.sourceBulk, scene.names, lod.source);
}

// LOD 0만 판 원본을 갖고, 뒤 LOD는 바로 앞 LOD의 절반이다. 머티리얼 슬롯은 셋이다.
inline bool MakeReduced(CookScene& scene, uint64 id, uint32 lods = 3) noexcept {
    return scene.Make(id, lods, 3) && scene.Edit([&](SkeletalMesh& value) noexcept {
        for (uint32 bone = TestBones; bone < SheetBones; ++bone) {
            if (!AddBone(scene.names, value.bones, static_cast<int32>(bone) - 1,
                         animation_test::PoseFor(bone))) {
                return false;
            }
        }

        for (uint32 lod = 1; lod < lods; ++lod) {
            value.sourceLods[lod].hasSource = false;
            value.sourceLods[lod].source = MeshSourceData(scene.allocator);
            value.sourceLods[lod].reduction.percentTriangles = 0.5f;
            value.sourceLods[lod].reduction.baseLod = static_cast<int32>(lod) - 1;
        }

        return StoreSheet(scene, value.sourceLods[0], SheetCells);
    });
}

inline uint32 Triangles(const SkinnedRenderLod& lod) noexcept {
    uint32 count = 0;
    for (const MeshRenderSection& section : lod.sections) {
        count += section.triangleCount;
    }

    return count;
}

inline MeshSectionInfoEntry EntryFor(int32 lod, int32 section, int32 material) noexcept {
    MeshSectionInfoEntry entry;
    entry.lod = lod;
    entry.section = section;
    entry.info.materialIndex = material;
    return entry;
}

} // namespace rocks::test::skeletal_mesh_reduction_test
