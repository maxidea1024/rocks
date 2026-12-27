#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks {

// 편집할 수 있는 메시에서 "요소 없음"을 뜻하는 번호다(Docs/Design/DynamicMesh 5.2절).
inline constexpr uint32 InvalidMeshId = NumericLimits<uint32>::Max();

// 요소 번호 둘이다. 모서리의 두 정점이나 두 삼각형에 쓴다. 없는 쪽은 InvalidMeshId다.
struct MeshIndexPair {
    uint32 ids[2] = {InvalidMeshId, InvalidMeshId};

    constexpr uint32& operator[](usize index) noexcept {
        return ids[index];
    }

    constexpr uint32 operator[](usize index) const noexcept {
        return ids[index];
    }

    constexpr bool Contains(uint32 id) const noexcept {
        return ids[0] == id || ids[1] == id;
    }

    friend constexpr bool operator==(const MeshIndexPair&, const MeshIndexPair&) noexcept = default;
};

} // namespace rocks
