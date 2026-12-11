#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>

namespace rocks::editor {

// Asset Browser 끌어 옮기기 연산이다(Docs/Design/RocksStrata 22.5절 ST8a5c 1 — UE
// FAssetDragDropOp): 끄는 항목(에셋·폴더 카드)의 논리 경로들을 쥔다. 장식 글자·판정 아이콘은 공용
// 바탕 EditorDragOperation이 한다(24.5절 세부 11).
//
// 사용 예(본체 — 목록 행 끌기 delegate):
//   auto op = SharedPtr<AssetBrowserDragOperation>::TryMake(allocator, allocator, shaper);
//   (void)op.Value()->Initialize(paths, Text::FromValue(firstAssetName));
//   return ui::PointerReply{.handled = true, .beginDrag = op.Value()};
//
// 수명: Application이 끌기 동안 쥔다. 경로는 복사해 둔다(모델이 다시 만들어져도 그대로다). UI
// 스레드 전용이다.
class AssetBrowserDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(AssetBrowserDragOperation, EditorDragOperation)

public:
    AssetBrowserDragOperation(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AssetBrowserDragOperation() noexcept override;

    // 경로(하나 이상)와 장식 글자를 둔다. 오류: 경로가 없으면 InvalidArgument, 두 번 부르면
    // AlreadyExists, 할당 실패.
    Result<void> Initialize(Span<const StringView> paths, Text label) noexcept;
    // 끄는 논리 경로들이다(본체 보기 순서).
    Span<const StringView> Paths() const noexcept;

private:
    Allocator& allocator_;
    Array<String> paths_;
    Array<StringView> views_;
};

} // namespace rocks::editor
