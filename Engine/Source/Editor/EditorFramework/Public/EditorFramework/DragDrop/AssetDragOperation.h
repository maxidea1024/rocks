#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 끄는 항목 하나다. 폴더는 asset과 type이 0이다.
struct AssetDragItem {
    // 논리 경로다("/Game/Sounds/Click").
    StringView path;
    AssetId asset{};
    TypeId type{};
};

// 에셋과 폴더를 끄는 연산이다(Docs/Design/RocksStrata 22.5절 ST8a5c — UE FAssetDragDropOp). Asset
// Browser가 시작하고, 폴더 옮기기와 그래프 편집기 같은 다른 창이 받는다. 받는 쪽은 id로 쓰고 경로는
// 표시와 폴더 옮기기에 쓴다.
//
// 사용 예(받는 쪽의 OnDragOver):
//   auto* drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
//   if (drag == nullptr) { return ui::DragOverReply::Unhandled; }
//   for (const AssetDragItem& item : drag->Items()) { ... item.asset, item.type ... }
//   drag->SetVerdict(ui::DragOverReply::Accept);
//
// 수명: Application이 끌기 동안 쥔다. 경로는 복사해 둔다. UI 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API AssetDragOperation final : public EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(AssetDragOperation, EditorDragOperation)

public:
    AssetDragOperation(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AssetDragOperation() noexcept override;

    // 항목(하나 이상)과 장식 글자를 둔다. 오류: 항목이 없으면 InvalidArgument, 두 번 부르면
    // AlreadyExists, 할당 실패.
    Result<void> Initialize(Span<const AssetDragItem> items, Text label) noexcept;

    // 끄는 항목이다(보기 순서).
    Span<const AssetDragItem> Items() const noexcept {
        return items_.View();
    }

    // 항목의 논리 경로만이다(같은 순서).
    Span<const StringView> Paths() const noexcept {
        return views_.View();
    }

private:
    Allocator& allocator_;
    Array<String> paths_;
    // 두 배열의 경로는 paths_의 글을 빌린다.
    Array<StringView> views_;
    Array<AssetDragItem> items_;
};

} // namespace rocks::editor
