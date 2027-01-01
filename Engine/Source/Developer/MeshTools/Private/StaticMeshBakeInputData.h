#pragma once

#include "StaticMeshBakeDisplacementData.h"
#include "StaticMeshLodInputs.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <MeshSource/MeshSourceData.h>
#include <MeshTools/StaticMeshBuilder.h>

// StaticMeshBakeInput이 담는 값이다(Docs/Design/Ignis 14.20.9절).
namespace rocks::mesh_cook {

// 쿠킹 LOD 하나다.
struct StaticMeshBakeLodInput {
    explicit StaticMeshBakeLodInput(Allocator& allocator) noexcept
        : source(allocator), sections(allocator) {
    }

    StaticMeshBakeLodInput(StaticMeshBakeLodInput&&) noexcept = default;
    StaticMeshBakeLodInput& operator=(StaticMeshBakeLodInput&&) noexcept = default;

    LodInput input;
    // 원본 자료의 사본이다. 앞 LOD를 줄이는 LOD는 원본을 읽지 않으므로 비어 있다.
    MeshSourceData source;
    Array<MeshBuildSectionInfo> sections;
};

struct StaticMeshBakeInputData {
    explicit StaticMeshBakeInputData(Allocator& allocator) noexcept
        : lods(allocator), slotNames(allocator), displacement(allocator) {
    }

    Array<StaticMeshBakeLodInput> lods;
    // 머티리얼 슬롯마다의 importedSlotName이다.
    Array<String> slotNames;
    // LOD 0을 미는 높이 그림이다. sources가 비었으면 밀지 않는다(Docs/Design/Ignis 14.8.10절).
    StaticMeshBakeDisplacementData displacement;
};

} // namespace rocks::mesh_cook
