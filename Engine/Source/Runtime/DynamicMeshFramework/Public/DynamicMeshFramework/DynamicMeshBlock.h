#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>

namespace rocks {

// DynamicMeshComponent가 저장하는 메시 byte의 한 조각이다(Docs/Design/DynamicMesh 6.2절). 리플렉션
// 배열에 담을 수 있는 수에 맞춰 나눈다. 모두 이으면 WriteDynamicMesh의 byte다. 마지막 조각만 짧다.
ROCKS_STRUCT()
struct DynamicMeshBlock {
    ROCKS_GENERATED_BODY()

    static constexpr usize MaxBytes = 1048576;

    explicit DynamicMeshBlock(Allocator& allocator) noexcept : bytes(allocator) {
    }

    ROCKS_PROPERTY(MaxElements = 1048576) Array<uint8> bytes;
};

} // namespace rocks
