#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

#include "MeshPartOrder.h"

namespace rocks::mesh_reduction {

// 줄이는 동안 떨어진 조각들을 좁은 자리에 모은다(Docs/Design/Polyte 2.2절).
//
// 축소 라이브러리는 메시 전체를 0–1로 줄인 좌표에서 float로 오차를 잰다. 5 cm인 카드가 125 m에
// 흩어져 있으면 좌표가 큰 쪽의 반올림이 카드의 오차만큼 커서, 좌표가 작은 쪽의 카드부터 없어진다.
// 접기는 한 조각 안에서만 일어나고 조각 사이의 거리는 쓰지 않으므로, 조각을 옮겨도 고르는 모서리의
// 뜻은 같다.
class MeshPartPacking {
public:
    explicit MeshPartPacking(Allocator& allocator) noexcept
        : original_(allocator), packed_(allocator), offsets_(allocator), vertexParts_() {
    }

    // positions를 조각마다 옮긴다. 조각이 하나이거나, 옮겨도 전체 크기가 줄지 않으면 그대로 둔다.
    // 자리가 같은 정점은 옮긴 뒤에도 같고, 다른 조각의 정점과는 겹치지 않는다. parts는 Unpack까지
    // 바뀌지 않아야 한다. 오류: 할당 실패(positions는 그대로다).
    Result<void> Pack(const MeshPartOrder& parts, Span<Vec3> positions) noexcept;

    // 조각을 제자리로 되돌린다. 줄이는 동안 움직이지 않은 정점은 처음 위치와 bit까지 같다.
    void Unpack(Span<Vec3> positions) noexcept;

private:
    // 옮기기 전과 뒤의 위치다. 옮기지 않았으면 비어 있다.
    Array<Vec3> original_;
    Array<Vec3> packed_;
    // 조각마다 옮긴 거리다.
    Array<Vec3d> offsets_;
    Span<const uint32> vertexParts_;
};

} // namespace rocks::mesh_reduction
