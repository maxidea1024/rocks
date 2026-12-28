#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// 코너마다 구한 접선이다(ComputeCornerTangents). 여러 코너가 값 하나를 나눠 쓴다.
//
// 사용 예:
//   const uint32 value = tangents.corners[usize{triangle} * 3 + corner];
//   if (value != InvalidMeshId) { use(tangents.values[value]); }
struct MeshCornerTangents {
    explicit MeshCornerTangents(Allocator& allocator) noexcept
        : corners(allocator), values(allocator) {
    }

    // 삼각형 번호 * 3 + 코너로 찾는 값의 번호다. UV가 없는 삼각형과 없는 삼각형은
    // InvalidMeshId다.
    Array<uint32> corners;
    // xyz는 접선, w는 쌍법선의 부호다(MeshAttributes::Tangents와 같다).
    Array<Vec4> values;
};

} // namespace rocks
