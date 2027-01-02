#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::plant {

// 줄기 단면의 모양이다(Docs/Design/Foliage 20.2절 — UE GetProfileMultiplier). 둘레에 고르게 놓은
// 반지름의 배수를 닫힌 곡선으로 잇는다. 채운 뒤 바뀌지 않아 여러 스레드가 함께 읽는다.
//
// 사용 예:
//   PlantProfileShape shape(allocator);
//   if (auto filled = shape.Fill(Move(radii)); !filled) { return filled; }
//   const float scale = shape.At(0.25f); // 위쪽에서 4분의 1바퀴 돈 곳
class PlantProfileShape {
public:
    explicit PlantProfileShape(Allocator& allocator) noexcept : radii_(allocator) {
    }

    // radii는 PlantProfile의 것이다. 오류: 셋보다 적거나 비유한 값이 있으면 InvalidArgument. 그러면
    // 이 값은 그대로다.
    ROCKS_PLANTGRAPHTOOLS_API Result<void> Fill(Array<float>&& radii) noexcept;

    // 위쪽 벡터에서 turn바퀴 돈 곳의 배수다. turn은 유한하고 어떤 값이어도 된다. 음수가 아니다.
    // 채우지 않았으면 1이다.
    ROCKS_PLANTGRAPHTOOLS_API float At(double turn) const noexcept;

    // 이웃한 정점이 spacing바퀴 떨어져 있을 때 그 자리에서 쓸 배수다. 값들이 정점보다 촘촘하면
    // 둘레의 평균이다. 아니면 At(turn)이다.
    ROCKS_PLANTGRAPHTOOLS_API float Around(double turn, double spacing) const noexcept;

    // 내용의 지문이다.
    const ContentHash& Hash() const noexcept {
        return hash_;
    }

private:
    Array<float> radii_;
    ContentHash hash_{};
};

} // namespace rocks::plant
