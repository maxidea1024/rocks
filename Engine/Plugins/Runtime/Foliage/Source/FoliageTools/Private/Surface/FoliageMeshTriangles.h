#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 정적 메시 LOD0의 삼각형이다(메시 공간 cm). 휜 메시면 휜 자리다.
struct FoliageMeshTriangles {
    usize Count() const noexcept {
        return indices.Size() / 3;
    }

    // triangle의 corner(0–2)번 꼭짓점이다.
    Vec3d Corner(usize triangle, usize corner) const noexcept {
        return Vec3d(positions[indices[triangle * 3 + corner]]);
    }

    // 세 꼭짓점의 색을 ratios(합이 1)로 섞은, 저장된 byte 값 그대로의 색이다. 색이 없는 메시면
    // 흰색이다.
    Color ColorAt(usize triangle, const Vec3d& ratios) const noexcept;

    Array<Vec3> positions{FoliageAllocator()};
    Array<uint32> indices{FoliageAllocator()};
    // 정점 색이 없는 메시면 비어 있다.
    Array<Color> colors{FoliageAllocator()};
    // 메시 상자의 대각선이다.
    double size = 0.0;
};

enum class FoliageMeshRead : uint8 {
    Always,
    // 정점 색이 없는 메시면 비워 둔다.
    OnlyColored
};

// 정적 메시 컴포넌트가 지금 보이는 메시를 읽는다. 오류: 메시를 아직 읽는 중 NotReady, 정점이
// 메모리에 없는 메시 Unsupported, 깨진 메시 CorruptData, 할당 실패.
Result<void> ReadFoliageMeshTriangles(World& world, ObjectHandle component, FoliageMeshRead wanted,
                                      FoliageMeshTriangles& out) noexcept;

} // namespace rocks
