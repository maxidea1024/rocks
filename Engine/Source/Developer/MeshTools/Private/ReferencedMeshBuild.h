#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <MeshSource/MeshSourceData.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <MeshTools/StaticMeshPacking.h>

#include "MeshAssemblyCollect.h"
#include "MeshDisplacementInput.h"

namespace rocks::mesh_cook {

// 대상 메시의 LOD를 빌드하는 데 드는 값의 사본이다(ReferencedMeshInput::build). 빌드는 Registry를
// 보지 않으므로 메시를 닫은 뒤에도, 다른 스레드에서도 할 수 있다.
struct ReferencedMeshBuild {
    explicit ReferencedMeshBuild(Allocator& allocator) noexcept
        : source(allocator), slotNames(allocator), sections(allocator), pack(allocator),
          displacement(allocator), assembly(allocator) {
    }

    // chain의 첫 입력이 빌드하는 원본이다. 그 입력이 비었으면(LodInput::empty) 비어 있다.
    MeshSourceData source;
    // 머티리얼 슬롯마다의 importedSlotName이다.
    Array<String> slotNames;
    // chain마다의 섹션 입력이다.
    Array<Array<MeshBuildSectionInfo>> sections;
    // 만들 LOD의 섹션 정보다.
    Array<MeshSectionInfo> pack;
    VirtualGeometrySettings settings;
    // 대상 자신(조립 메시면 바탕)을 미는 높이 그림이다. ReferencedMeshInput::assembly나 displaced가
    // 참일 때만 있다.
    Array<MeshDisplacementSource> displacement;
    // ReferencedMeshInput::assembly가 참일 때만 있다.
    MeshAssemblyInput assembly;
    // 만든 메시의 모양을 정하는 값만의 키다(Docs/Design/Ignis 14.8.9절 5항). First와 Part만 채운다.
    ContentHash modelKey{};
    // 대상에 LOD 그룹이 있어 프로파일이 모양을 바꿀 수 있다.
    bool usesLodGroup = false;
};

} // namespace rocks::mesh_cook
