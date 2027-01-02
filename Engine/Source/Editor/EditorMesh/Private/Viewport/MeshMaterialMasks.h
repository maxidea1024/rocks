#pragma once

#include <Base/Types.h>
#include <Collision/MaterialMaskData.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks::editor {

// 마스크를 보일 머티리얼 슬롯이다.
struct MeshMaskSlot {
    uint32 slot = 0;
    // MeshMaterialMasks::masks의 번호다.
    usize mask = 0;
};

// 메시의 슬롯이 쓰는 물리 재질 마스크다. 같은 마스크를 쓰는 슬롯은 masks의 한 칸을 나눠 쓴다.
struct MeshMaterialMasks {
    explicit MeshMaterialMasks(Allocator& allocator) noexcept : masks(allocator), slots(allocator) {
    }

    Array<SharedPtr<const MaterialMaskData>> masks;
    Array<MeshMaskSlot> slots;
};

} // namespace rocks::editor
