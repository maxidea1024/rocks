#pragma once

#include "AnimationGraphPoseWatch.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::editor {

// 그래프 창이 자세를 지켜보는 노드들이다(Docs/Design/AnimationGraph 28.3절). 노드의 id가 열쇠이고
// 켠 차례로 있다. 에셋에 적지 않고 실행 취소의 대상도 아니다. 볼 수 있는 노드인지는 부르는 쪽이
// 가린다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)watches.Toggle(selected.View(), false);   // 메뉴의 Toggle Pose Watch
//   for (const AnimationGraphPoseWatch& watch : watches.Items()) { ... }
class AnimationGraphPoseWatches final {
public:
    explicit AnimationGraphPoseWatches(Allocator& allocator) noexcept : items_(allocator) {
    }

    AnimationGraphPoseWatches(const AnimationGraphPoseWatches&) = delete;
    AnimationGraphPoseWatches& operator=(const AnimationGraphPoseWatches&) = delete;

    Span<const AnimationGraphPoseWatch> Items() const noexcept {
        return items_.View();
    }

    // 지켜보지 않으면 null이다. 다음 변경까지 유효하다.
    const AnimationGraphPoseWatch* Find(Guid node) const noexcept;

    // 내용이 바뀔 때마다 커진다. 1부터다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 노드마다 따로 뒤집는다: 없으면 켜고, 임시인 것은 남게 하고, 남는 것은 끈다. followsSelection
    // (Watch Selected Nodes)이면 남는 것을 끄는 대신 임시로 바꾼다. 오류: 할당 실패. 그때 목록은
    // 그대로다.
    Result<void> Toggle(Span<const Guid> nodes, bool followsSelection) noexcept;
    // 임시인 것을 selected에 맞춘다. 풀린 것은 끄고 새것은 켠다. 남는 것은 그대로다. 오류: 위와
    // 같다.
    Result<void> Follow(Span<const Guid> selected) noexcept;
    // 임시인 것을 모두 끈다.
    void DropTemporary() noexcept;

    void Remove(Span<const Guid> nodes) noexcept;
    void SetVisible(Guid node, bool isVisible) noexcept;
    // 알파는 쓰지 않는다.
    void SetColor(Guid node, LinearColor color) noexcept;
    void SetPresent(Guid node, bool isPresent) noexcept;
    void Clear() noexcept;

private:
    usize IndexOf(Guid node) const noexcept;
    // 목록 끝에 더한다. 자리는 미리 잡아 둔다.
    void Append(Guid node, bool isTemporary) noexcept;
    // 켠 차례의 끝으로 옮긴다.
    void MoveToEnd(usize index) noexcept;
    void RemoveAt(usize index) noexcept;
    Result<void> Reserve(usize added) noexcept;

    Array<AnimationGraphPoseWatch> items_;
    uint64 revision_ = 1;
    uint64 nextOrder_ = 1;
    // 지금까지 준 색의 수다.
    uint32 colorCount_ = 0;
};

} // namespace rocks::editor
