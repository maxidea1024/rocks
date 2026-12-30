#pragma once

#include <DynamicMesh/MeshIndexPair.h>

namespace rocks {

// 요소 번호 셋이다. 삼각형의 세 정점이나 세 모서리에 쓴다.
struct MeshIndexTriple {
    uint32 ids[3] = {InvalidMeshId, InvalidMeshId, InvalidMeshId};

    constexpr uint32& operator[](usize index) noexcept {
        return ids[index];
    }

    constexpr uint32 operator[](usize index) const noexcept {
        return ids[index];
    }

    // id가 든 자리(0–2)다. 없으면 3이다.
    constexpr uint32 IndexOf(uint32 id) const noexcept {
        return ids[0] == id ? 0 : ids[1] == id ? 1 : ids[2] == id ? 2 : 3;
    }

    constexpr bool Contains(uint32 id) const noexcept {
        return IndexOf(id) != 3;
    }

    friend constexpr bool operator==(const MeshIndexTriple&,
                                     const MeshIndexTriple&) noexcept = default;
};

} // namespace rocks
