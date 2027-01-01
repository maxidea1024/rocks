#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Base/Guid.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// Outliner 끌어 부모 바꾸기 연산이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.5절 세부 11
// — UE FActorDragDropOp·FFolderDragDropOp): 끄는 Actor handle과 폴더 id들을 쥔다. 장식 글자·판정
// 아이콘은 공용 바탕 EditorDragOperation이 한다. Outliner가 만들고, Actor를 받는 다른 패널도
// 읽는다.
//
// 사용 예(본체 — 트리 행 끌기 delegate):
//   auto op = SharedPtr<OutlinerDragOperation>::TryMake(allocator, allocator, shaper);
//   (void)op.Value()->Initialize(actors, folders, Text::FromValue(firstActorName));
//   return ui::PointerReply{.handled = true, .beginDrag = op.Value()};
//
// 수명: Application이 끌기 동안 쥔다. handle은 복사해 둔다(끄는 사이 지워진 Actor는 판정이
// 거부한다 — NotActor). UI 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API OutlinerDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(OutlinerDragOperation, EditorDragOperation)

public:
    OutlinerDragOperation(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~OutlinerDragOperation() noexcept override;

    // Actor·폴더(합쳐 하나 이상)와 장식 글자를 둔다. 오류: 둘 다 비었으면 InvalidArgument, 두 번
    // 부르면 AlreadyExists, 할당 실패.
    Result<void> Initialize(Span<const ObjectHandle> actors, Span<const Guid> folders,
                            Text label) noexcept;
    // 끄는 Actor들이다(트리 선택 순서).
    Span<const ObjectHandle> Actors() const noexcept;
    // 끄는 폴더들이다(트리 선택 순서).
    Span<const Guid> Folders() const noexcept;

private:
    Array<ObjectHandle> actors_;
    Array<Guid> folders_;
};

} // namespace rocks::editor
