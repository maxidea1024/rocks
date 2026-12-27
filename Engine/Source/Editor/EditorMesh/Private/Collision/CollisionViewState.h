#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <MeshTools/Collision/CollisionEditing.h>

namespace rocks::editor {

// 정적 메시 창에서 고른 충돌 형상과 단순 충돌 보기의 켬이다(Docs/Design/MeshEditor 16.4절 1 — UE
// FStaticMeshEditor::SelectedPrims·bShowSimpleCollision). 메뉴, viewport 그리기와 클릭이 함께 본다.
// 고르기는 실행 취소 대상이 아니다. 소유 스레드 전용이다.
//
// 형상을 고르면 보기가 켜지고, 보기를 끄면 고른 것이 비워진다.
//
// 사용 예:
//   Array<CollisionShapeRef> added(allocator);
//   ... // 형상을 더한다
//   state.Select(Move(added));
class CollisionViewState final {
public:
    explicit CollisionViewState(Allocator& allocator) noexcept : selected_(allocator) {
    }

    CollisionViewState(const CollisionViewState&) = delete;
    CollisionViewState& operator=(const CollisionViewState&) = delete;

    // 고른 차례이고 끝이 마지막에 고른 것이다. 다음 바뀜까지 유효하다.
    Span<const CollisionShapeRef> Selected() const noexcept {
        return selected_.View();
    }

    bool IsSelected(const CollisionShapeRef& shape) const noexcept;

    // 고른 것을 shapes로 바꾼다. 비지 않았으면 보기를 켠다.
    void Select(Array<CollisionShapeRef>&& shapes) noexcept;
    // shape를 마지막에 고른 것으로 더한다(이미 골랐으면 끝으로 옮긴다). 오류: 할당 실패(그대로다).
    Result<void> Add(const CollisionShapeRef& shape) noexcept;
    // shape를 뺀다. 고르지 않았으면 아무것도 하지 않는다.
    void Remove(const CollisionShapeRef& shape) noexcept;
    void Clear() noexcept;

    bool IsShown() const noexcept {
        return shown_;
    }

    // 단순 충돌 보기를 켜고 끈다. 끄면 고른 것을 비운다.
    void SetShown(bool shown) noexcept;

    // collision에 없는 형상을 고른 것에서 뺀다(문서가 바뀔 때).
    void KeepExisting(const SimpleCollision& collision) noexcept;

    // 고른 것이나 보기가 바뀔 때마다 부른다(하나만). 부르는 동안 다시 걸 수 없다.
    void SetOnChanged(Delegate<void()>&& changed) noexcept {
        changed_ = Move(changed);
    }

private:
    void Notify() noexcept;

    Array<CollisionShapeRef> selected_;
    bool shown_ = false;
    Delegate<void()> changed_;
};

} // namespace rocks::editor
