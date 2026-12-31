#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <SkeletonView/SkeletonItemRef.h>

namespace rocks::editor {

class SkeletonModel;

// 스킨 메시 창에서 고른 본·가상 본·소켓이다(Docs/Design/MeshEditor 17.3절 2). Skeleton 탭과
// viewport가 함께 본다. 고르기는 실행 취소 대상이 아니다. 소유 스레드 전용이다.
//
// 사용 예:
//   selection.OnChanged().TryAddRaw(this, &Tree::ShowPicked);
//   selection.SelectOne({.kind = SkeletonItemKind::Bone, .name = hand});
class ROCKS_SKELETONVIEW_API SkeletonSelection final {
public:
    explicit SkeletonSelection(Allocator& allocator) noexcept
        : items_(allocator), changed_(allocator), picked_(allocator) {
    }

    SkeletonSelection(const SkeletonSelection&) = delete;
    SkeletonSelection& operator=(const SkeletonSelection&) = delete;

    // 고른 차례이고 끝이 마지막에 고른 것이다. 다음 바뀜까지 유효하다.
    Span<const SkeletonItemRef> Items() const noexcept {
        return items_.View();
    }

    bool IsSelected(const SkeletonItemRef& item) const noexcept;
    // 고른 것 가운데 소켓이 있는지다. 있으면 Details는 소켓만 보인다.
    bool HasSocket() const noexcept;

    // 고른 것을 items로 바꾼다. items는 겹치지 않아야 한다.
    void Select(Array<SkeletonItemRef>&& items) noexcept;
    // 오류: 할당 실패(고른 것은 그대로다).
    Result<void> SelectOne(const SkeletonItemRef& item) noexcept;
    // 고른 것이면 빼고 아니면 마지막에 더한다. 오류: 할당 실패(그대로다).
    Result<void> Toggle(const SkeletonItemRef& item) noexcept;
    void Clear() noexcept;

    // model에 없는 항목을 빼고, 남은 항목의 이름을 model의 글(대소문자)로 맞춘다. 에셋이 바뀐 뒤에
    // 부른다. OnChanged로 알리지 않는다 — 모델이 바뀐
    // 것을 듣는 쪽(SkeletonState::OnModelChanged)이 고른 것도 다시 읽는다.
    void KeepIn(const SkeletonModel& model) noexcept;

    // 고른 것이 바뀔 때마다 부른다(KeepIn은 빼고).
    MulticastDelegate<void()>& OnChanged() noexcept {
        return changed_;
    }

    // 고를 때마다 부른다. 같은 것을 다시 골라도 부른다: Details는 마지막에 고른 것을 보인다.
    MulticastDelegate<void()>& OnPicked() noexcept {
        return picked_;
    }

    // 이미 고른 것을 다시 눌렀다. OnPicked로만 알린다.
    void NotifyPicked() noexcept {
        picked_.Broadcast();
    }

private:
    Array<SkeletonItemRef> items_;
    MulticastDelegate<void()> changed_;
    MulticastDelegate<void()> picked_;
};

} // namespace rocks::editor
