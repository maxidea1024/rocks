#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::editor {

// 쓰지 않는 커브 에셋을 뺀 뒤 curveAssets에 남을 원소다(Docs/Design/InputActions 9.6절). 남은
// 원소는 Hard 참조로 함께 쿠킹되므로, 커브 칸을 고치거나 모디파이어·채널을 지운 뒤 정리한다. 객체를
// 만지지 않는 계산이다.
//
// 사용 예:
//   Array<uint32> slots(allocator);
//   (void)TryCollectCurveSlots(context.data, slots);
//   CurveSlotPlan plan(allocator);
//   if (plan.TryBuild(slots.View(), context.curveAssets.Size()) && plan.Changes()) {
//       // plan.Kept()에 없는 원소를 뒤에서부터 하나 빼고 그때마다 PullCurveSlots를 부른다.
//   }
class CurveSlotPlan final {
public:
    explicit CurveSlotPlan(Allocator& allocator) noexcept;

    // slots는 데이터에 적힌 slot 모두다(NoCurveAssetSlot과 되풀이를 담아도 된다). assetCount는 지금
    // curveAssets의 크기다. 오류: 할당 실패 OutOfMemory(전에 지은 계산은 그대로다).
    Result<void> TryBuild(Span<const uint32> slots, usize assetCount) noexcept;

    // 남길 원소의 번호다(오름차순).
    Span<const uint32> Kept() const noexcept {
        return kept_.View();
    }

    // 빠지는 원소가 있는지다.
    bool Changes() const noexcept {
        return kept_.Size() != assetCount_;
    }

private:
    Array<uint32> kept_;
    usize assetCount_ = 0;
};

} // namespace rocks::editor
