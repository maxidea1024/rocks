#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

namespace rocks::render {

// 인스턴스 묶음 하나의 voxel 상자 기억이다(VoxelGroupTracker, Docs/Design/Renderer 55.5절 RSI3a).
// 상자는 world 축이고 primitive 원점에서 잰 값(cm)이다. float로 바깥쪽 반올림했다.
struct VoxelMeshGroup {
    struct Box {
        Vec3 min;
        Vec3 max;
    };

    struct Chunk {
        // 점유한 자리의 bit다. 0이면 나머지 값은 뜻이 없다.
        uint64 occupied = 0;
        // local 행렬의 해시와, random·custom data의 해시다.
        uint64 shape = 0;
        uint64 values = 0;
        // 점유한 자리 상자의 합이다.
        Box box;
    };

    explicit VoxelMeshGroup(Allocator& allocator) noexcept : slots(allocator), chunks(allocator) {
    }

    // 자리마다 하나다(chunk 수 × InstanceChunkSlots). 빈 자리의 값은 뜻이 없다.
    Array<Box> slots;
    Array<Chunk> chunks;
};

} // namespace rocks::render
