#pragma once

#include "../Details/FoliageDetailsServices.h"
#include "../Details/FoliageTypeDetailsLayout.h"
#include "../Details/FoliageTypeEditing.h"
#include "FoliagePaletteServices.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>

namespace rocks {

namespace editor {

class InspectorView;

} // namespace editor

namespace ui {

class CommandList;
class NoticeBox;
class VerticalStack;

} // namespace ui

// 고른 타입의 세부 정보다(Docs/Design/Foliage 11.11절 "세부 정보"). 초점이 이 안에 있으면 Undo와
// Redo가 에셋의 기록에 듣는다.
//
// 사용 예:
//   auto pane = SharedPtr<FoliageDetailsPane>::TryMake(allocator, allocator, palette, details);
//   ROCKS_RETURN_IF_ERROR(pane.Value()->Initialize());
//   ROCKS_RETURN_IF_ERROR(pane.Value()->Refresh(chosen, isReapplying));   // 모드가 알릴 때마다
//   pane.Value()->Release();                                             // 모드가 끝날 때
//
// 수명: 에셋 세션보다 먼저 Release한다. UI 스레드 전용이다.
class FoliageDetailsPane final : public ui::Element {
    ROCKS_UI_ELEMENT(FoliageDetailsPane, ui::Element)

public:
    FoliageDetailsPane(Allocator& allocator, const FoliagePaletteServices& services,
                       const FoliageDetailsServices& details) noexcept;
    ~FoliageDetailsPane() noexcept override;

    // 오류: details에 editors가 없으면 NotReady, 두 번 AlreadyExists, 요소를 만들지 못함.
    Result<void> Initialize() noexcept;
    // types를 보인다. 배치 밖에서 부른다. 오류: 할당과 요소의 오류.
    Result<void> Refresh(Span<const AssetId> types, bool isReapplying) noexcept;
    // 보이던 타입을 놓는다. 그 뒤의 Refresh는 아무 일도 하지 않는다. 두 번 불러도 된다.
    void Release() noexcept;

    // --- 시험용
    editor::InspectorView* Inspector() const noexcept {
        return inspector_.Get();
    }
    ui::NoticeBox* ReadOnlyNotice() const noexcept {
        return notice_.Get();
    }
    FoliageTypeEditing& Editing() noexcept {
        return editing_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

private:
    Result<void> BuildInspector() noexcept;
    Result<void> BuildStack() noexcept;
    Result<void> MapCommands() noexcept;
    // 에셋의 편집 기반이 생겼으면 시작한다.
    Result<bool> EnsureStarted() noexcept;

    Allocator& allocator_;
    FoliagePaletteServices services_;
    FoliageDetailsServices details_;
    FoliageTypeEditing editing_;
    FoliageTypeDetailsLayout layout_;
    editor::InspectorInstanceLayout layouts_[1];

    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::NoticeBox> notice_;
    SharedPtr<editor::InspectorView> inspector_;
    SharedPtr<ui::CommandList> commandList_;
    // 지금 대상을 고칠 수 없게 보이는지다.
    bool isReadOnly_ = false;
    bool isReleased_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
