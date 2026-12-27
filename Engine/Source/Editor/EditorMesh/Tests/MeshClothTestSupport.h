#pragma once

#include "MeshImportFlowTestSupport.h"

#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>

// 스킨 메시 천 화면 시험의 공용 장면이다(Docs/Design/MeshEditor 12.7절 — MeshDetailsClothTests.cpp·
// MeshClothingStateTests.cpp·MeshClothingPanelTests.cpp).
namespace mesh_cloth_test {

using namespace mesh_import_flow_test;

constexpr StringView ClothFields[] = {"clothing", "sourceLods"};
// 시험 천의 시뮬레이션 정점 수다.
constexpr uint32 ClothTestVertices = 3;

// 삼각형 하나짜리 시뮬레이션 메시의 천 LOD다. 정점 셋 가운데 fixed개가 고정이다.
inline ClothingLod MakeClothLod(Allocator& allocator, int32 fixed) noexcept {
    ClothingLod lod(allocator);
    for (uint32 vertex = 0; vertex < ClothTestVertices; ++vertex) {
        CHECK(lod.simMesh.positions.TryPushBack(
            Vec3(static_cast<float>(vertex) * 10.0f, vertex == 2 ? 10.0f : 0.0f, 0)));
        CHECK(lod.simMesh.normals.TryPushBack(Vec3(0, 0, 1)));
        CHECK(lod.simMesh.indices.TryPushBack(vertex));
    }

    lod.simMesh.maxBoneWeights = 4;
    lod.simMesh.fixedVertexCount = fixed;
    return lod;
}

inline bool PushMask(Scene& scene, ClothingLod& lod, StringView name, ClothWeightTarget target,
                     bool enabled, float value) noexcept {
    ClothWeightMap mask(scene.allocator);
    mask.name = scene.Intern(name);
    mask.target = target;
    mask.enabled = enabled;
    bool made = true;
    for (uint32 vertex = 0; vertex < ClothTestVertices; ++vertex) {
        made = made && mask.values.TryPushBack(value).IsOk();
    }

    return made && lod.weightMaps.TryPushBack(Move(mask)).IsOk();
}

// Body 스킨 메시에 천 둘을 더한다: "Cloak"(LOD 둘 — 고정 정점 1·0), "Belt"(LOD 하나). masks면
// Cloak LOD 0에 "Reach"(Max Distance, 켬, 값 5)·"Spare"(Max Distance, 끔, 값 7)·"Loose"(None, 끔,
// 값 0), LOD 1에 "Air"(Drag, 끔, 값 1)를 둔다.
inline bool AddCloths(Scene& scene, bool masks) noexcept {
    struct Cloth {
        StringView name;
        uint32 lods;
    };

    const Cloth cloths[] = {{"Cloak", 2}, {"Belt", 1}};
    bool made = true;
    const bool edited = scene.EditBody(ClothFields, [&](SkeletalMesh& mesh) noexcept {
        for (const Cloth& one : cloths) {
            made = made &&
                   scene.Registry().AddElement(scene.Access(), scene.body, mesh.clothing).IsOk();
            if (!made) {
                return;
            }

            ClothingData& data = mesh.clothing[mesh.clothing.Size() - 1];
            data.name = scene.Intern(one.name);
            for (uint32 lod = 0; lod < one.lods; ++lod) {
                made =
                    made &&
                    data.lods.TryPushBack(MakeClothLod(scene.allocator, lod == 0 ? 1 : 0)).IsOk();
            }

            for (usize lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
                made = made && data.lodMap.TryPushBack(ClothNoLod).IsOk();
            }
        }

        if (made && masks) {
            Array<ClothingLod>& lods = mesh.clothing[0].lods;
            made = PushMask(scene, lods[0], "Reach", ClothWeightTarget::MaxDistance, true, 5.0f) &&
                   PushMask(scene, lods[0], "Spare", ClothWeightTarget::MaxDistance, false, 7.0f) &&
                   PushMask(scene, lods[0], "Loose", ClothWeightTarget::None, false, 0.0f) &&
                   PushMask(scene, lods[1], "Air", ClothWeightTarget::Drag, false, 1.0f);
        }
    });
    return edited && made;
}

// Rig 스킨 메시에 LOD 하나와 마스크 "Hem"(Max Distance, 켬, 값 9)이 있는 천을 더한다.
inline bool AddRigCloth(Scene& scene, StringView name) noexcept {
    bool made = true;
    const auto add = [&](SkeletalMesh& mesh) noexcept {
        made = scene.Registry().AddElement(scene.Access(), scene.rig, mesh.clothing).IsOk();
        if (!made) {
            return;
        }

        ClothingData& data = mesh.clothing[mesh.clothing.Size() - 1];
        data.name = scene.Intern(name);
        made = data.lods.TryPushBack(MakeClothLod(scene.allocator, 0)).IsOk() &&
               PushMask(scene, data.lods[0], "Hem", ClothWeightTarget::MaxDistance, true, 9.0f);
    };
    return scene.EditMesh<SkeletalMesh>(scene.rigDoc, scene.rig, ClothFields, add) && made;
}

// name이 글 text의 이름인지다.
inline bool NameIs(Scene& scene, Name name, StringView text) noexcept {
    return name == scene.Intern(text);
}

} // namespace mesh_cloth_test
