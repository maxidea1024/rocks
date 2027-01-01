#pragma once

#include "FoliagePaletteServices.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/DragDrop/EditorDropHint.h>
#include <Object/AssetId.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Element.h>

namespace rocks {

class FoliagePaletteBar;
class FoliagePaletteCommands;
class FoliagePaletteViews;
class FoliageTypeAdder;
struct FoliagePanelLink;

namespace ui {

class ActionButton;
class Frame;
class TextLabel;
class VerticalStack;

} // namespace ui

// 식생 패널의 팔레트다(Docs/Design/Foliage 11.9절 — UE SFoliagePalette). 위에서부터 더하기와
// 찾기, 타입의 보기, 수와 액터를 맞추는 단추다. Asset Browser의 에셋을 어디에나 놓을 수 있다.
//
// 사용 예:
//   auto pane = SharedPtr<FoliagePalettePane>::TryMake(allocator, allocator, services, link);
//   ROCKS_RETURN_IF_ERROR(pane.Value()->Initialize());
//   ROCKS_RETURN_IF_ERROR(pane.Value()->Refresh());   // 모드가 알릴 때마다
//
// link의 모드가 null이 되면 아무 일도 하지 않는다. UI 스레드 전용이다.
class FoliagePalettePane final : public ui::Element {
    ROCKS_UI_ELEMENT(FoliagePalettePane, ui::Element)

public:
    FoliagePalettePane(Allocator& allocator, const FoliagePaletteServices& services,
                       SharedPtr<FoliagePanelLink> link) noexcept;
    ~FoliagePalettePane() noexcept override;

    // 오류: 두 번 AlreadyExists, 할당과 글자와 구독의 오류.
    Result<void> Initialize() noexcept;
    // 모드의 지금 목록에 맞춘다. 배치 밖에서 부른다. 오류: 할당과 요소의 오류.
    Result<void> Refresh() noexcept;

    // --- 시험용
    FoliagePaletteBar& Bar() const noexcept {
        return *bar_;
    }
    FoliagePaletteViews& Views() const noexcept {
        return *views_;
    }
    FoliagePaletteCommands& Commands() const noexcept {
        return *commands_;
    }
    FoliageTypeAdder& Adder() const noexcept {
        return *adder_;
    }
    ui::TextLabel* EmptyHint() const noexcept {
        return emptyHint_.Get();
    }
    ui::TextLabel* Total() const noexcept {
        return total_.Get();
    }
    ui::ActionButton* UpdateActorsButton() const noexcept {
        return updateActors_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;

private:
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;

    Result<void> BuildWorkers() noexcept;
    Result<void> BuildParts() noexcept;
    Result<void> BuildFooter() noexcept;
    Result<void> BuildHints() noexcept;
    Result<void> BuildStack() noexcept;
    Result<void> RefreshFooter() noexcept;
    void HandleSearch(StringView text) noexcept;
    void ReflectSelection() noexcept;
    void ShowDropHint(ui::DragOverReply verdict) noexcept;

    Allocator& allocator_;
    FoliagePaletteServices services_;
    SharedPtr<FoliagePanelLink> link_;
    SharedPtr<FoliagePaletteCommands> commands_;
    SharedPtr<FoliageTypeAdder> adder_;

    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<FoliagePaletteBar> bar_;
    SharedPtr<FoliagePaletteViews> views_;
    SharedPtr<ui::TextLabel> total_;
    SharedPtr<ui::ActionButton> updateActors_;
    // 타입이 없거나 걸러서 비었을 때의 글이다.
    SharedPtr<ui::TextLabel> emptyHint_;
    // 놓을 수 있는 것을 끄는 동안 팔레트를 덮는 글이다.
    SharedPtr<ui::Frame> dropCover_;
    SharedPtr<ui::TextLabel> dropHint_;
    editor::EditorDropHint dropMark_;
    // 에셋의 이름과 저장이 바뀐 것을 듣는다. 0이면 듣지 않는다.
    uint64 assetListener_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
