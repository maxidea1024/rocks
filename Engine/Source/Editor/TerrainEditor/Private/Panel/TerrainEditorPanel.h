#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainRegionExport.h"
#include "../Mode/TerrainEditChoice.h"
#include "../Tools/TerrainToolMode.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <EditorViewport/Modes/EditorModeListener.h>
#include <Inspector/InspectorAssetContext.h>
#include <Terrain/TerrainAllocator.h>
#include <UiCore/Element.h>

namespace rocks {

class TerrainEditMode;
class TerrainFileFormatRegistry;
class TerrainFileDialog;
class TerrainPanelLayout;
enum class TerrainToolKind : uint8;

namespace editor {

class EditorModeManager;
class InspectorValueEditors;
class InspectorView;
struct PanelContext;

} // namespace editor

namespace ui {

class Application;
class Button;
class NoticeBox;
class SegmentedControl;
class TextComboBox;
class TextLabel;
class TextShaper;
class ToolBar;
class ToolBarBuilder;
class UiTimer;
class VerticalStack;

} // namespace ui

// 지형 편집 모드의 패널이다(Docs/Design/Terrain 7.9.6절 — UE FLandscapeToolKit과
// FLandscapeEditorDetails). 위에서부터 편집할 수 없는 까닭, 탭, 도구 막대, 도구 설명, 대상 지형,
// 도구의 설정이다. 모드가 알리면(EditorModeListener) 다음 프레임에 모아서 맞춘다. 알림 안에서는
// World를 읽지 않는다.
//
// 사용 예(TerrainEditMode::MakePanel):
//   auto panel = SharedPtr<TerrainEditorPanel>::TryMake(allocator, allocator, shaper);
//   auto made = panel.Value()->Initialize({.mode = this, .modes = &modes, .formats = &formats,
//                                          .editors = &inspector->ValueEditors()});
//
// 수명: 모드가 끝나기 직전(OnActiveModeLeaving)에 스스로 모드를 놓는다. 그 뒤로는 꺼진 화면이고,
// 다시 켠 모드는 새 패널을 만든다. modes와 editors는 이 패널보다 오래 산다. UI 스레드 전용이다.
class TerrainEditorPanel final : public ui::Element, private editor::EditorModeListener {
    ROCKS_UI_ELEMENT(TerrainEditorPanel, ui::Element)

public:
    struct Args {
        TerrainEditMode* mode = nullptr;
        editor::EditorModeManager* modes = nullptr;
        const TerrainFileFormatRegistry* formats = nullptr;
        const editor::InspectorValueEditors* editors = nullptr;
        // 머티리얼 줄이 쓴다.
        editor::InspectorAssetContext assets{};
    };

    TerrainEditorPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~TerrainEditorPanel() noexcept override;

    // 셸이 패널에 준 것에서 에셋 줄이 쓰는 것을 고른다(Args::assets).
    static editor::InspectorAssetContext AssetsOf(const editor::PanelContext& context) noexcept;

    // 화면을 만들고 켜진 모드에 붙는다. 한 번만 부른다. 오류: 요소를 만들지 못함, 할당 실패(붙지
    // 않은 채다 — 버린다).
    Result<void> Initialize(const Args& args) noexcept;

    // 미룬 맞춤을 지금 한다(창 없는 시험. 화면에서는 다음 프레임이 한다).
    void FlushPending() noexcept;

    bool IsAttached() const noexcept {
        return mode_ != nullptr;
    }

    // --- 시험용
    editor::InspectorView* Inspector() const noexcept {
        return inspector_.Get();
    }
    ui::NoticeBox* BlockNotice() const noexcept {
        return notice_.Get();
    }
    // 붙지 않은 패치의 알림과 단추다(15.11절).
    ui::NoticeBox* PatchNotice() const noexcept {
        return patchNotice_.Get();
    }
    // 스크립트 brush의 알림이다(18.10.4절).
    ui::NoticeBox* ScriptBrushNotice() const noexcept {
        return scriptBrushNotice_.Get();
    }
    ui::Button* FixPatchesButton() const noexcept {
        return fixPatches_.Get();
    }
    ui::SegmentedControl* ToolModes() const noexcept {
        return toolModes_.Get();
    }
    ui::ToolBar* Tools(TerrainToolMode mode) const noexcept {
        return tools_[static_cast<usize>(mode)].Get();
    }
    ui::TextComboBox* TargetCombo() const noexcept {
        return targets_.Get();
    }
    ui::TextLabel* Description() const noexcept {
        return description_.Get();
    }
    TerrainFileDialog* FileDialog() const noexcept {
        return dialog_.Get();
    }
    TerrainFileDialog* LayerFileDialog() const noexcept {
        return layerDialog_.Get();
    }
    TerrainFileDialog* RegionFileDialog() const noexcept {
        return regionDialog_.Get();
    }
    TerrainFileDialog* RegionLayerFileDialog() const noexcept {
        return regionLayerDialog_.Get();
    }
    TerrainPanelLayout* Layout() const noexcept {
        return layout_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void OnUpdateRequested(editor::EditorModeManager& modes) noexcept override;
    void OnActiveModeLeaving(editor::EditorModeManager& modes,
                             editor::EditorMode* mode) noexcept override;

    Result<void> BuildParts(const Args& args) noexcept;
    Result<void> BuildInspector(const Args& args) noexcept;
    Result<void> BuildStack() noexcept;
    Result<void> BuildPatchNotice() noexcept;
    Result<void> BuildScriptBrushNotice() noexcept;
    Result<void> BuildToolModes() noexcept;
    // 탭마다 도구 막대 하나다. 지금 탭의 것만 보인다.
    Result<void> BuildTools() noexcept;
    void AddTool(ui::ToolBarBuilder& builder, TerrainToolKind kind) noexcept;
    // 관찰을 끝내고 설정 문서를 놓는다. 두 번 불러도 된다.
    void Release() noexcept;

    void Schedule() noexcept;
    void Refresh() noexcept;
    Result<void> RefreshNotice() noexcept;
    Result<void> RefreshToolModes() noexcept;
    Result<void> RefreshDescription() noexcept;
    Result<void> RefreshTargets() noexcept;
    void ChooseToolMode(TerrainToolMode mode) noexcept;
    void ChooseTarget(int32 index) noexcept;
    void Browse() noexcept;
    void BrowseExport() noexcept;
    void BrowseLayer(StringView layer) noexcept;
    void BrowseRegion() noexcept;
    void SaveRegion(StringView folder, const TerrainRegionExport::Item& item) noexcept;
    bool IsSavingRegion() const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    TerrainEditMode* mode_ = nullptr;
    editor::EditorModeManager* modes_ = nullptr;

    SharedPtr<TerrainPanelLayout> layout_;
    editor::InspectorInstanceLayout layouts_[1];
    SharedPtr<TerrainFileDialog> dialog_;
    // 칠 layer의 파일을 고른다.
    SharedPtr<TerrainFileDialog> layerDialog_;
    // 영역 상자의 파일을 고른다. 고른 것을 받는 곳이 다르다.
    SharedPtr<TerrainFileDialog> regionDialog_;
    // 영역 상자의 칠 layer를 내보낼 파일을 고른다.
    SharedPtr<TerrainFileDialog> regionLayerDialog_;

    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::NoticeBox> notice_;
    // 알림과 단추를 함께 보이고 감춘다.
    SharedPtr<ui::VerticalStack> patches_;
    SharedPtr<ui::NoticeBox> patchNotice_;
    SharedPtr<ui::NoticeBox> scriptBrushNotice_;
    SharedPtr<ui::Button> fixPatches_;
    SharedPtr<ui::SegmentedControl> toolModes_;
    SharedPtr<ui::ToolBar> tools_[TerrainToolModeCount];
    SharedPtr<ui::TextLabel> description_;
    SharedPtr<ui::TextComboBox> targets_;
    SharedPtr<editor::InspectorView> inspector_;

    // 콤보의 항목이다.
    Array<TerrainEditChoice> choices_{TerrainAllocator()};
    SharedPtr<ui::UiTimer> frameTimer_;
    // frameTimer_를 건 창이다(탭이 다른 창으로 옮겨지거나 창이 먼저 사라질 수 있다).
    WeakPtr<ui::Application*> frameTimerApp_;
    bool isPending_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
