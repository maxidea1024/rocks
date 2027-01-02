#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

// 묶기의 입력이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.3절).
namespace rocks::mesh_batch {

// 묶을 컴포넌트 하나다. 인스턴스 변환은 묶기 World 좌표(= 최상위 원본 레벨 좌표)다.
struct SourceMesh {
    explicit SourceMesh(Allocator& allocator) noexcept
        : name(allocator), record(allocator), transforms(allocator), customData(allocator) {
    }

    // 묶기 World 안 Actor의 Entity ID와 컴포넌트 이름이다(정렬 순서).
    Guid actor;
    String name;
    Array<uint8> record;
    bool standsAlone = false;
    Array<Transform> transforms;
    // 인스턴스마다 customFloats개씩 이은 값이다.
    Array<float> customData;
    int32 customFloats = 0;
};

} // namespace rocks::mesh_batch
