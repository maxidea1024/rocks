#pragma once

#include "../Details/FoliageDetailsServices.h"
#include "FoliagePaletteServices.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorViewport/Modes/EditorModeListener.h>
#include <UiCore/Element.h>

namespace rocks {

class FoliageEditorMode;
struct FoliagePanelLink;
class FoliageTypesArea;
class FoliageToolOptions;

namespace editor {

class EditorMode;
class EditorModeManager;

} // namespace editor

namespace ui {

class Application;
class NoticeBox;
class TextLabel;
class TextShaper;
class UiTimer;
class VerticalStack;
class WrapStack;

} // namespace ui

// 식생 모드의 패널이다(Docs/Design/Foliage 11.11절 — UE SFoliageEdit). 위에서부터 편집할 수 없는
// 까닭, 도구 줄, 고른 도구의 이름, 붓 설정과 필터, 타입의 팔레트와 세부 정보다. 모드가
// 알리면(EditorModeListener) 다음 프레임에 모아서 맞춘다.
//
// 사용 예(FoliageEditorMode::MakePanel):
//   auto panel = SharedPtr<FoliageEditorPanel>::TryMake(allocator, allocator, shaper);
//   auto made = panel.Value()->Initialize({.mode = this, .modes = &modes});
//
// 수명: 모드가 끝나기 직전(OnActiveModeLeaving)에 스스로 모드를 놓는다. 그 뒤로는 꺼진 화면이고,
// 다시 켠 모드는 새 패널을 만든다. modes는 이 패널보다 오래 산다. UI 스레드 전용이다.
class FoliageEditorPanel final : public ui::Element, private editor::EditorModeListener {
    ROCKS_UI_ELEMENT(FoliageEditorPanel, ui::Element)

public:
    struct Args {
        FoliageEditorMode* mode = nullptr;
        editor::EditorModeManager* modes = nullptr;
        // 팔레트가 쓰는 셸의 것이다. shaper는 패널의 것을 쓴다.
        FoliagePaletteServices services;
        FoliageDetailsServices details;
    };

    FoliageEditorPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~FoliageEditorPanel() noexcept override;

    // 화면을 만들고 켜진 모드에 붙는다. 한 번만 부른다. 오류: 빈 인자 InvalidArgument, 두 번째
    // AlreadyExists, 요소를 만들지 못함, 할당 실패(붙지 않은 채다. 버린다).
    Result<void> Initialize(const Args& args) noexcept;

    // 미룬 맞춤을 지금 한다(창 없는 시험. 화면에서는 다음 프레임이 한다).
    void FlushPending() noexcept;

    bool IsAttached() const noexcept {
        return modes_ != nullptr;
    }

    // --- 시험용
    ui::NoticeBox* BlockNotice() const noexcept {
        return notice_.Get();
    }
    ui::WrapStack* Tools() const noexcept {
        return tools_.Get();
    }
    ui::TextLabel* ToolName() const noexcept {
        return toolName_.Get();
    }
    FoliageToolOptions* Options() const noexcept {
        return options_.Get();
    }
    FoliageTypesArea* Types() const noexcept {
        return types_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void OnUpdateRequested(editor::EditorModeManager& modes) noexcept override;
    void OnActiveModeLeaving(editor::EditorModeManager& modes,
                             editor::EditorMode* mode) noexcept override;

    Result<void> BuildParts(FoliageEditorMode& mode) noexcept;
    Result<void> BuildTypes(FoliagePaletteServices services,
                            const FoliageDetailsServices& details) noexcept;
    Result<void> BuildStack() noexcept;
    // 모드를 놓는다. 두 번 불러도 된다.
    void Release() noexcept;
    void Schedule() noexcept;
    void Refresh() noexcept;
    Result<void> RefreshNotice(const FoliageEditorMode& mode) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    // 붙어 있는 동안만 있다.
    editor::EditorModeManager* modes_ = nullptr;
    SharedPtr<FoliagePanelLink> link_;

    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::NoticeBox> notice_;
    SharedPtr<ui::WrapStack> tools_;
    SharedPtr<ui::TextLabel> toolName_;
    SharedPtr<FoliageToolOptions> options_;
    SharedPtr<FoliageTypesArea> types_;

    SharedPtr<ui::UiTimer> frameTimer_;
    // frameTimer_를 건 창이다. 탭이 다른 창으로 옮겨지거나 창이 먼저 사라질 수 있다.
    WeakPtr<ui::Application*> frameTimerApp_;
    bool isPending_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
