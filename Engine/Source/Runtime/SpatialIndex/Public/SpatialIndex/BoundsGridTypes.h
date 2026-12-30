#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Math/Rect.h>

// BoundsGrid2의 공개 값 타입이다(Docs/Design/SpatialIndex.ko.md 5.3절). 좌표 단위는 소비자가
// 정한다(노드 그래프는 캔버스 좌표). 모든 경계는 닫힌 집합이며 경계 접촉은 겹침이다.
namespace rocks::spatial {

// 대상을 가리키는 세대 번호 handle이다. 발급한 BoundsGrid2에서만 의미가 있다. 대상을 지우거나
// Clear하면 낡은 handle(StaleHandle)이 된다. 기본값은 빈 handle이다.
struct BoundsGridHandle {
    SlotHandle slot;

    [[nodiscard]] constexpr bool IsNull() const noexcept {
        return slot.generation == 0;
    }

    friend constexpr bool operator==(BoundsGridHandle left, BoundsGridHandle right) noexcept {
        return left.slot.index == right.slot.index && left.slot.generation == right.slot.generation;
    }
};

// BoundsGrid2::TryCreate의 설정이다. 범위를 어기면 InvalidArgument다.
struct BoundsGridConfig {
    // 셀 한 변이다(유한한 양수). 대상의 보통 크기와 비슷하거나 조금 크게 둔다. 작으면 대상 하나가
    // 여러 셀에 들고, 크면 질의가 걸리지 않는 대상을 많이 본다.
    double cellSize = 512.0;
    // 대상 하나를 등록할 셀 수의 상한이다(1 이상). 넘으면 질의마다 전부 보는 목록에 둔다.
    uint32 maxCellsPerItem = 64;
};

// 질의 결과 하나다. visitor가 받는 참조는 그 호출 동안만 유효하다.
struct BoundsGridHit {
    BoundsGridHandle handle;
    uint64 userValue = 0;
    Box2<double> bounds;
};

// 저장 상태의 수다(측정·시험용).
struct BoundsGridStats {
    uint32 items = 0;
    // 셀 대신 목록에 있는 큰 대상 수다.
    uint32 largeItems = 0;
    // 비어 있지 않은 셀 수다.
    uint32 cells = 0;
    // 대상과 셀의 짝 수다.
    uint32 memberships = 0;
};

} // namespace rocks::spatial
