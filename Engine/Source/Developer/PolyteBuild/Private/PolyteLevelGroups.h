#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PolyteBuild/PolyteClusterSet.h>

// 한 단계의 cluster를 함께 줄일 묶음으로 나누고 경계를 잠근다(Docs/Design/Polyte 2.4절
// 1·2, 10.3.7절, 11.3.3절).
namespace rocks::polyte_build {

// 나누지 않고 한 묶음에 넣을 것 하나다.
struct LevelItem {
    // 삼각형 cluster다. 이웃과 함께 쓰는 정점이 없는 것(voxel cluster, 붙임)이면 null이고 상자로
    // 묶는다.
    const PolyteCluster* triangles = nullptr;
    Vec3 boxMin{};
    Vec3 boxMax{};
    // 묶음 하나의 합이 PolyteGroupMaxClusters를 넘지 않게 한다. 그 절반 이하여야 한다.
    uint32 weight = 1;
};

struct LevelGroups {
    explicit LevelGroups(Allocator& allocator) noexcept
        : starts(allocator), children(allocator), locked(allocator), lockStarts(allocator),
          alone(allocator) {
    }

    uint32 Count() const noexcept {
        return starts.IsEmpty() ? 0 : static_cast<uint32>(starts.Size() - 1);
    }

    // 묶음의 항목 번호다. 작은 번호부터다.
    Span<const uint32> Children(uint32 group) const noexcept {
        return children.View().Slice(starts[group], starts[usize{group} + 1] - starts[group]);
    }

    // 자식 차례로 이어 붙인 삼각형 cluster 정점마다의 잠금 표시다. 다른 묶음과 함께 쓰는 위치가
    // 1이다.
    Span<const uint8> Locked(uint32 group) const noexcept {
        return locked.View().Slice(lockStarts[group],
                                   lockStarts[usize{group} + 1] - lockStarts[group]);
    }

    // 묶음마다 children과 locked 안 시작 자리다(묶음 수 + 1개).
    Array<uint32> starts;
    Array<uint32> children;
    Array<uint8> locked;
    Array<usize> lockStarts;
    // 짝이 없어 이번 단계에 줄이지 않는 항목이다.
    Array<uint32> alone;
};

// 항목을 묶음으로 나눈다. 무게의 합이 PolyteGroupMaxClusters 이하면 모두 한 묶음이다. keepAlone이
// 거짓이면 무게 1로 혼자 남은 것은 alone에 넣고, 참이면 그것도 묶음 하나가 된다. 임시 메모리는
// out의 할당기에서 받는다. 오류: 할당 실패.
Result<void> GroupPolyteLevel(const PolyteClusterSet& set, Span<const LevelItem> items,
                              bool keepAlone, LevelGroups& out) noexcept;

} // namespace rocks::polyte_build
