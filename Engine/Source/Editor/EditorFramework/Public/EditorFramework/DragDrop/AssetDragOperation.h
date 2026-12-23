#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>

namespace rocks::editor {

// 끄는 항목 하나다. path는 Initialize 동안만 빌린다.
struct AssetDragItem {
    // 논리 경로다.
    StringView path{};
    // 폴더 카드다(거짓이면 에셋). 폴더와 에셋이 같은 경로일 수 있어 경로만으로는 모른다.
    bool folder = false;
};

// 에셋 끌기 연산이다(Docs/Design/RocksStrata 22.5절 ST8a5c 1·33.13절 11 — UE
// FAssetDragDropOp): 끄는 항목(에셋·폴더 카드)의 논리 경로들을 쥔다. Asset Browser가 시작하고
// 폴더와 Inspector 에셋 칸이 받는다. 에셋만 받는 곳은 Assets를 본다(폴더가 빠진다). 장식
// 글자·판정 아이콘은 공용 바탕 EditorDragOperation이 한다(24.5절 세부 11).
//
// 사용 예(끌기 시작):
//   auto op = SharedPtr<AssetDragOperation>::TryMake(allocator, allocator, shaper);
//   (void)op.Value()->Initialize(items, Text::FromValue(firstAssetName));
//   return ui::PointerReply{.handled = true, .beginDrag = op.Value()};
// 사용 예(받는 쪽):
//   auto* op = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
//   if (op == nullptr) { return ui::DragOverReply::Unhandled; }
//
// 수명: Application이 끌기 동안 쥔다. 경로는 복사해 둔다(모델이 다시 만들어져도 그대로다). UI
// 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API AssetDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(AssetDragOperation, EditorDragOperation)

public:
    AssetDragOperation(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AssetDragOperation() noexcept override;

    // 항목(하나 이상)과 장식 글자를 둔다. 오류: 항목이 없으면 InvalidArgument, 두 번 부르면
    // AlreadyExists, 할당 실패.
    Result<void> Initialize(Span<const AssetDragItem> items, Text label) noexcept;
    // 끄는 논리 경로 전부다(폴더 포함, 본체 보기 순서).
    Span<const StringView> Paths() const noexcept;
    // 끄는 에셋의 논리 경로다(폴더 제외, 본체 보기 순서 — UE FAssetDragDropOp::GetAssets).
    Span<const StringView> Assets() const noexcept;

private:
    Allocator& allocator_;
    Array<String> paths_;
    Array<StringView> views_;
    Array<StringView> assets_;
};

} // namespace rocks::editor
