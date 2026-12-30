#pragma once

#include "AnimationSlotUseReason.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ActionButton;
class ListView;
class StackPanel;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 막힌 슬롯 편집이 고쳐야 할 에셋의 목록이다(Docs/Design/AnimationComposition 13.17.7절 — UE의
// "Slot References" 창). 찾고 저장하고 다시 하는 것은 쓰는 쪽의 일이다. UI 스레드 전용이다.
//
// 사용 예:
//   auto list = SharedPtr<AnimationSlotUseList>::TryMake(allocator, allocator, shaper);
//   (void)list.Value()->Initialize({.onOpened = open, .onSaved = save, .onRetried = retry,
//                                   .onClosed = close});
//   (void)list.Value()->Show(title, Move(rows));
class AnimationSlotUseList final : public ui::Element, public ui::TableRowSource {
    ROCKS_UI_ELEMENT(AnimationSlotUseList, ui::Element)

public:
    struct Row {
        AssetId asset{};
        TypeId type{};
        Text name{};
        Text kind{};
        AnimationSlotUseReason reason = AnimationSlotUseReason::Content;
    };

    struct Calls {
        // 줄을 두 번 눌렀다.
        Delegate<void(AssetId, TypeId)> onOpened{};
        // 저장만 하면 되는 줄의 에셋을 저장한다.
        Delegate<void()> onSaved{};
        Delegate<void()> onRetried{};
        Delegate<void()> onClosed{};
    };

    AnimationSlotUseList(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AnimationSlotUseList() noexcept override;

    // 처음에는 숨어 있다. 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 부품의 오류.
    Result<void> Initialize(Calls&& calls) noexcept;
    // 줄과 함수를 놓고 숨긴다. 요소는 탭이 더 쥘 수 있다.
    void Release() noexcept;

    // 막힌 편집과 그것을 막은 에셋을 보인다. canSave가 거짓이면 Save Listed가 꺼진다. rows가 비면
    // 이제 Retry를 누를 수 있다고 알린다.
    Result<void> Show(const Text& title, Array<Row>&& rows, bool canSave) noexcept;
    // 줄을 비우고 숨긴다.
    void Hide() noexcept;
    bool IsShown() const noexcept;

    Span<const Row> Rows() const noexcept {
        return rows_.View();
    }

    ui::ListView* List() const noexcept {
        return list_.Get();
    }

    ui::ActionButton* SaveButton() const noexcept {
        return save_.Get();
    }

    ui::ActionButton* RetryButton() const noexcept {
        return retry_.Get();
    }

    ui::ActionButton* CloseButton() const noexcept {
        return close_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

    // ---- ui::TableRowSource ----

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    Result<SharedPtr<ui::StackPanel>> MakeButtons() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    Calls calls_{};
    Array<Row> rows_;
    SharedPtr<ui::StackPanel> column_;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<ui::TextLabel> steps_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::ActionButton> save_;
    SharedPtr<ui::ActionButton> retry_;
    SharedPtr<ui::ActionButton> close_;
};

} // namespace rocks::editor
