#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/DragOperation.h>

namespace rocks::ui {

class DragDecorator;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// Asset Browser 끌어 옮기기 연산이다(Docs/Design/RocksStrata 22.5절 ST8a5c 1 — UE
// FAssetDragDropOp): 끄는 항목(에셋·폴더 카드)의 논리 경로들과 장식 글자를 쥔다. 장식은 UiFramework
// DragDecorator이고, 놓을 곳 판정(SetVerdict)에 따라 확인(Accept)·금지(Reject) 아이콘을 보인다(판정
// 없음이면 아이콘 없음 — UE FDecoratedDragDropOp).
//
// 사용 예(본체 — 목록 행 끌기 delegate):
//   auto op = SharedPtr<AssetBrowserDragOperation>::TryMake(allocator, allocator, shaper);
//   (void)op.Value()->Initialize(paths, Text::FromValue("Rock"));
//   return ui::PointerReply{.handled = true, .beginDrag = op.Value()};
//
// 수명: Application이 끌기 동안 쥔다. 경로는 복사해 둔다(모델이 다시 만들어져도 그대로다). UI
// 스레드 전용이다.
class AssetBrowserDragOperation final : public ui::DragOperation {
    ROCKS_UI_DRAG_OPERATION(AssetBrowserDragOperation, ui::DragOperation)

public:
    AssetBrowserDragOperation(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AssetBrowserDragOperation() noexcept override;

    // 경로(하나 이상)와 장식 글자를 둔다. 오류: 경로가 없으면 InvalidArgument, 두 번 부르면
    // AlreadyExists, 할당 실패.
    Result<void> Initialize(Span<const StringView> paths, Text label) noexcept;
    // 끄는 논리 경로들이다(본체 보기 순서).
    Span<const StringView> Paths() const noexcept;
    // 놓을 곳 판정을 장식 아이콘에 보인다(같은 값이면 아무것도 하지 않는다).
    void SetVerdict(ui::DragOverReply verdict) noexcept;
    ui::DragOverReply Verdict() const noexcept {
        return verdict_;
    }

    Result<SharedPtr<ui::Element>> MakeDecorator(Allocator& allocator) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    Array<String> paths_;
    Array<StringView> views_;
    Text label_;
    WeakPtr<ui::DragDecorator> decorator_;
    ui::DragOverReply verdict_ = ui::DragOverReply::Unhandled;
};

} // namespace rocks::editor
