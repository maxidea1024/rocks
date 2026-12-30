#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Localization/Text.h>
#include <UiCore/DragOperation.h>

namespace rocks::ui {
class DragDecorator;
class TextShaper;
} // namespace rocks::ui

namespace rocks::editor {

// 편집기 패널 끌기 연산의 공용 바탕이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.5절 세부
// 11 — UE FDecoratedDragDropOp): 커서 옆 장식(UiFramework DragDecorator)에 글자와 놓을 곳 판정
// 아이콘(받음 확인·거부 금지·없음)을 보인다. 판정에 이유 글(UE SetToolTip — "Cannot attach to
// itself")을 주면 그동안 기본 글자 대신 보인다. 끄는 내용은 파생이 쥔다(Asset Browser 경로·Outliner
// Actor).
//
// 사용 예(파생):
//   class ActorDragOperation final : public EditorDragOperation {
//       ROCKS_UI_DRAG_OPERATION(ActorDragOperation, EditorDragOperation)
//   public:
//       using EditorDragOperation::EditorDragOperation;
//   };
//   op->SetLabel(Text::FromValue(actor.Name()));
//   op->SetVerdict(ui::DragOverReply::Reject, Text(Loc("Self", "Cannot attach to itself")));
//
// 수명: Application이 끌기 동안 쥔다. UI 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API EditorDragOperation : public ui::DragOperation {
    ROCKS_UI_DRAG_OPERATION(EditorDragOperation, ui::DragOperation)

public:
    explicit EditorDragOperation(SharedPtr<ui::TextShaper> shaper) noexcept;
    ~EditorDragOperation() noexcept override;

    // 기본 장식 글자다(끌기 시작 전 — 장식은 시작 때 만든다. 뒤에 바꾸면 장식도 바꾼다).
    void SetLabel(Text label) noexcept;
    const Text& Label() const noexcept {
        return label_;
    }

    // 놓을 곳 판정을 장식 아이콘에 보인다. hint가 있으면 기본 글자 대신 보인다(없으면 기본
    // 글자로 돌아간다). 같은 판정·글이면 아무것도 하지 않는다. 장식을 바꾸지 못하면 Warning이다.
    void SetVerdict(ui::DragOverReply verdict, Optional<Text> hint = {}) noexcept;
    ui::DragOverReply Verdict() const noexcept {
        return verdict_;
    }

    // 지금 장식에 보일 글자다(이유 글이 있으면 그것 — self-test).
    const Text& ShownText() const noexcept;

    Result<SharedPtr<ui::Element>> MakeDecorator(Allocator& allocator) noexcept override;

private:
    void UpdateDecorator() noexcept;

    SharedPtr<ui::TextShaper> shaper_;
    Text label_;
    Optional<Text> hint_;
    WeakPtr<ui::DragDecorator> decorator_;
    ui::DragOverReply verdict_ = ui::DragOverReply::Unhandled;
};

} // namespace rocks::editor
