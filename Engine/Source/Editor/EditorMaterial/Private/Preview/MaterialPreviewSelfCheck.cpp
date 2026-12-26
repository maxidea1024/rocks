#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPreview.h"

#include "../Apply/MaterialApplyFlow.h"
#include "../EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/NativeClass.h>
#include <Platform/Clock.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Menus/MenuRow.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>

// 머티리얼 미리보기의 self-check다(Docs/Design/MaterialEditor 6장·12.6절 ME6b).
namespace rocks::editor {

namespace {

constexpr StringView MaterialPreviewCaptureName = "MaterialPreview.ppm";
constexpr StringView MaterialPreviewCubeCaptureName = "MaterialPreviewCube.ppm";
constexpr StringView MaterialPreviewShaderBallCaptureName = "MaterialShaderBall.ppm";
constexpr StringView MaterialPreviewSlotsCaptureName = "MaterialSlots.ppm";
constexpr StringView MaterialPreviewArrowCaptureName = "MaterialLightArrow.ppm";
constexpr StringView MaterialPreviewMenuCaptureName = "MaterialPreviewSceneMenu.ppm";
constexpr StringView MaterialPreviewNoPostCaptureName = "MaterialPreviewNoPost.ppm";
constexpr StringView MaterialPreviewSkeletalCaptureName = "MaterialSkeletalMesh.ppm";
constexpr StringView MaterialFlatCaptureName = "MaterialFlatPreview.ppm";
constexpr StringView MaterialFlatMenuCaptureName = "MaterialFlatMenu.ppm";
// self-test가 메시·머티리얼 준비를 기다리는 상한(초)이다(실패 판정만 — 준비 신호로 끝난다).
constexpr double MaterialPreviewReadySeconds = 300.0;
// 구를 큐브로 바꿨을 때 바뀌어야 하는 창 그림의 몫이다(창의 5분의 1인 미리보기에서 두 도형의
// 윤곽·명암이 다른 넓이보다 작고 툴바 아이콘보다 크다).
constexpr float MaterialPreviewMinimumChange = 0.003f;
// 후처리는 구석을 조금 어둡게 하고 색온도를 조금 옮길 뿐이라 작은 차이도 센다(sRGB 8bit).
constexpr int32 MaterialPreviewPostTolerance = 2;

// 아이콘이 icon인 툴바 콤보를 찾는다(도형 콤보는 지금 도형의 아이콘을 보인다).
ui::ToolBarComboButton* FindIconCombo(ui::Element& root, const ui::VectorImageKey& icon) noexcept {
    if (auto* combo = ui::ElementCast<ui::ToolBarComboButton>(&root);
        combo != nullptr && combo->Block() != nullptr && combo->Block()->icon == icon) {
        return combo;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* child = root.ChildAt(index);
        ui::ToolBarComboButton* found = child != nullptr ? FindIconCombo(*child, icon) : nullptr;
        if (found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

// 그림이 앞 비교 뒤로 least 이상 바뀌었는가다. 비교 함수가 없으면 참이다.
bool HasChanged(const PanelSelfCheckContext& context, float least) noexcept {
    return !context.imageChange.IsBound() || context.imageChange.Execute() >= least;
}

// root 아래 마지막 하위 메뉴 줄이다(도형 메뉴의 "Material Slots").
ui::MenuRow* LastSubMenuRow(ui::Element& root) noexcept {
    for (usize index = root.ChildCount(); index > 0; --index) {
        ui::Element* child = root.ChildAt(index - 1);
        ui::MenuRow* found = child != nullptr ? LastSubMenuRow(*child) : nullptr;
        if (found != nullptr) {
            return found;
        }
    }

    auto* row = ui::ElementCast<ui::MenuRow>(&root);
    return row != nullptr && row->HasSubMenu() ? row : nullptr;
}

// 슬롯 하위 메뉴까지 열어 그 화면을 남긴다.
bool CaptureSlotMenu(ui::Element& viewport, MaterialPreviewShape shape,
                     const PanelSelfCheckContext& context) noexcept {
    ui::ToolBarComboButton* combo = FindIconCombo(viewport, MaterialPreviewShapeInfoOf(shape).icon);
    if (combo == nullptr || !combo->Open() || !context.drawFrames.Execute() ||
        combo->MenuContent() == nullptr) {
        return false;
    }

    ui::MenuRow* slots = LastSubMenuRow(*combo->MenuContent());
    const bool shown = slots != nullptr && slots->Open() && context.drawFrames.Execute() &&
                       slots->IsOpen() && context.capture.Execute(MaterialPreviewSlotsCaptureName);
    combo->Close();
    return shown;
}

// combo가 폭이 모자라 넘침 메뉴로 들어간 툴바다(보이면 null).
ui::ToolBar* FindOverflowingToolBar(ui::ToolBarComboButton& combo) noexcept {
    ui::ToolBar* bar = nullptr;
    for (ui::Element* parent = combo.Parent(); bar == nullptr && parent != nullptr;
         parent = parent->Parent()) {
        bar = ui::ElementCast<ui::ToolBar>(parent);
    }

    if (bar == nullptr) {
        return nullptr;
    }

    for (usize index = 0; index < bar->BlockCount(); ++index) {
        if (bar->BlockElement(index) == &combo && bar->IsBlockClipped(index)) {
            return bar;
        }
    }

    return nullptr;
}

// root 아래에서 아이콘이 icon인 하위 메뉴 줄을 찾는다.
ui::MenuRow* FindIconRow(ui::Element& root, const ui::VectorImageKey& icon) noexcept {
    if (auto* row = ui::ElementCast<ui::MenuRow>(&root);
        row != nullptr && row->HasSubMenu() && row->Icon() == icon) {
        return row;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* child = root.ChildAt(index);
        ui::MenuRow* found = child != nullptr ? FindIconRow(*child, icon) : nullptr;
        if (found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

// 넘침 메뉴에서 아이콘이 icon인 하위 메뉴까지 펼쳐 캡처한다.
bool CaptureOverflowMenu(ui::ToolBar& bar, const ui::VectorImageKey& icon, StringView capture,
                         const PanelSelfCheckContext& context) noexcept {
    ui::ToolBarComboButton* overflow = bar.OverflowButton();
    if (overflow == nullptr || !overflow->Open()) {
        return false;
    }

    ui::MenuRow* row = context.drawFrames.Execute() && overflow->MenuContent() != nullptr
                           ? FindIconRow(*overflow->MenuContent(), icon)
                           : nullptr;
    const bool shown = row != nullptr && !row->LabelText().IsEmpty() && row->Open() &&
                       context.drawFrames.Execute() && row->IsOpen() &&
                       context.capture.Execute(capture);
    overflow->Close();
    return shown;
}

// 아이콘이 icon인 툴바 메뉴를 펼쳐 캡처한다. 폭이 모자라면 넘침 메뉴에서 펼친다.
bool CaptureToolBarMenu(ui::Element& root, const ui::VectorImageKey& icon, StringView capture,
                        const PanelSelfCheckContext& context) noexcept {
    ui::ToolBarComboButton* combo = FindIconCombo(root, icon);
    if (combo == nullptr) {
        return false;
    }

    if (ui::ToolBar* bar = FindOverflowingToolBar(*combo); bar != nullptr) {
        return CaptureOverflowMenu(*bar, icon, capture, context);
    }

    if (!combo->Open()) {
        return false;
    }

    const bool shown = context.drawFrames.Execute() && combo->MenuContent() != nullptr &&
                       context.capture.Execute(capture);
    combo->Close();
    return shown;
}

// draw()로 프레임을 그리며 isShown()이 참이 되기를 기다린다. 방금 한 편집이 갱신을 시작하도록 먼저
// 한 프레임을 그린다. 문제가 생기거나(hasFailed) 너무 오래 걸리면 거짓이다.
template <class Draw, class IsShown, class HasFailed>
bool DrawUntil(const Draw& draw, const IsShown& isShown, const HasFailed& hasFailed) noexcept {
    const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
    const uint64 start = platform::MonotonicTicks();
    if (!draw()) {
        return false;
    }

    while (!isShown()) {
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) / frequency;
        if (hasFailed() || elapsed > MaterialPreviewReadySeconds || !draw()) {
            return false;
        }
    }

    // 마지막으로 올라온 자원까지 그린 다음 프레임을 찍는다.
    return draw();
}

} // namespace

bool MaterialPreview::DrawSelfCheckFrame(const PanelSelfCheckContext& context) noexcept {
    // self-test의 프레임은 확장의 갱신을 부르지 않을 수 있다.
    Update();
    return context.drawFrames.Execute();
}

bool MaterialPreview::IsScreenUpdating() const noexcept {
    return isDomainPending_ || isSwitchingNode_ || isAdapting_ ||
           (applying_ != nullptr && applying_->IsUpdating());
}

bool MaterialPreview::WaitUntilShown(const PanelSelfCheckContext& context) noexcept {
    const auto isShown = [this]() noexcept {
        MaterialRenderInfo info;
        const MaterialRenderCache* materials = scenes_->Materials();
        // 모든 슬롯을 껐으면 편집 중인 머티리얼을 아무도 쓰지 않는다.
        const bool isMaterialReady = !ShowsMaterial(mesh_.Read().slots) ||
                                     (materials != nullptr && materials->Find(shownAsset_, info) &&
                                      info.state == MaterialRenderState::Ready);
        return !isFlat_ && !IsScreenUpdating() && !viewport_->IsFramePending() &&
               viewport_->Hint() == EditorPreviewHint::None && viewport_->View().HasSceneImage() &&
               !scenes_->IsContentLoading() && isMaterialReady;
    };
    if (DrawUntil([&]() noexcept { return DrawSelfCheckFrame(context); }, isShown,
                  [this]() noexcept { return problem_ != MaterialPreviewProblem::None; })) {
        return true;
    }

    Log::Error(LogEditorMaterial,
               "The preview did not settle: problem {Problem}, flat {Flat}, updating {Updating}, "
               "frame pending {Pending}, hint {Hint}, image {Image}, loading {Loading}",
               static_cast<uint32>(problem_), isFlat_, IsScreenUpdating(),
               viewport_->IsFramePending(), static_cast<uint32>(viewport_->Hint()),
               viewport_->View().HasSceneImage(), scenes_->IsContentLoading());
    return false;
}

bool MaterialPreview::SelfCheckFlat(const PanelSelfCheckContext& context) noexcept {
    const auto isShown = [this]() noexcept {
        // 앞 판의 그림이 남아 있을 수 있으므로 사본을 쓰고 새 판이 올 때까지 기다린다.
        return IsFlatShown() && !IsScreenUpdating() &&
               viewport_->Hint() == EditorPreviewHint::None && !flat_->Image()->IsWaiting() &&
               flat_->Image()->Brush() && flat_->Image()->Asset() == shownAsset_ &&
               !scenes_->IsContentLoading();
    };
    if (!DrawUntil([&]() noexcept { return DrawSelfCheckFrame(context); }, isShown,
                   [this]() noexcept { return problem_ != MaterialPreviewProblem::None; })) {
        return false;
    }

    // 저장된 설정과 관계없이 배경이 바뀌는 것을 본다.
    const MaterialFlatLook before = flat_->Look();
    flat_->ShowLook(MaterialPreviewBackground::SolidColor, false);
    if (!DrawSelfCheckFrame(context)) {
        return false;
    }

    (void)HasChanged(context, 0.0f);
    flat_->ShowLook(MaterialPreviewBackground::Checkerboard, true);
    const bool passed = DrawSelfCheckFrame(context) &&
                        HasChanged(context, MaterialPreviewMinimumChange) &&
                        context.capture.Execute(MaterialFlatCaptureName) &&
                        CaptureToolBarMenu(*flat_->ToolBar().Root(), MaterialFlatViewIcon,
                                           MaterialFlatMenuCaptureName, context);
    flat_->ShowLook(before.background, before.showsBorder);
    return passed;
}

bool MaterialPreview::CaptureLightArrow(const PanelSelfCheckContext& context) noexcept {
    EditorViewportView& view = viewport_->View();
    const Result<Box2<float>> bounds = view.GetGeometry().WindowBounds();
    if (!bounds) {
        return false;
    }

    const ui::KeyChord chord{.key = input::Key::L};
    const input::InputEvent down = input::InputEvent::KeyDown(chord.key);
    const input::InputEvent up = input::InputEvent::KeyUp(chord.key);
    ui::PointerEvent pointer{ui::PointerEventType::Down, bounds.Value().Center()};
    pointer.button = input::MouseButton::Left;
    // 움직이지 않으므로 조명이 그대로이고 저장할 것도 없다.
    const bool shown = viewport_->OnKeyEvent({.input = down, .chord = chord}).IsHandled() &&
                       view.OnPointerEvent(pointer).handled && context.drawFrames.Execute() &&
                       (!context.imageChange.IsBound() || context.imageChange.Execute() > 0.0f) &&
                       context.capture.Execute(MaterialPreviewArrowCaptureName);
    pointer.type = ui::PointerEventType::Up;
    (void)view.OnPointerEvent(pointer);
    (void)viewport_->OnKeyEvent({.input = up, .chord = chord});
    return shown;
}

bool MaterialPreview::CheckPostProcessing(const PanelSelfCheckContext& context) noexcept {
    // 메뉴의 명령은 사용자 프로필에 저장하므로 장면만 바꾼다. Realtime을 꺼서, 후처리가 바뀐
    // 것만으로 다시 그리는지 보고(원격 접속이면 꺼진 채 시작한다) 시간 누적의 떨림이 차이로 세지
    // 않게 한다.
    EditorViewportView& view = viewport_->View();
    const bool isRealtime = view.IsRealtime();
    view.SetRealtime(false);
    ROCKS_ON_SCOPE_EXIT {
        view.SetRealtime(isRealtime);
    };
    if (!WaitUntilShown(context)) {
        return false;
    }

    const bool before = scene_->IsPostProcessingEnabled();
    const auto show = [this, &context](bool enabled) noexcept {
        const bool compares =
            context.keptImage.IsBound() && context.keptImage.Execute(true, 0) >= 0.0f;
        if (!scene_->SetPostProcessingEnabled(enabled) || !WaitUntilShown(context)) {
            return false;
        }

        float change = 0.0f;
        const auto hasChanged = [&]() noexcept {
            change = context.keptImage.Execute(false, MaterialPreviewPostTolerance);
            return change >= MaterialPreviewMinimumChange;
        };
        const bool changed =
            !compares || DrawUntil([&]() noexcept { return DrawSelfCheckFrame(context); },
                                   hasChanged, []() noexcept { return false; });
        if (!changed) {
            Log::Error(LogEditorMaterial,
                       "Post processing {State} changed only {Change} of the picture",
                       enabled ? StringView("on") : StringView("off"), change);
        }

        // 다음 비교의 기준 그림을 남긴다.
        return HasChanged(context, 0.0f) && changed;
    };
    const bool changed =
        show(!before) && (!before || context.capture.Execute(MaterialPreviewNoPostCaptureName));
    return show(before) && changed;
}

bool MaterialPreview::CheckSlotToggle(const PanelSelfCheckContext& context) noexcept {
    const uint64 chosen = slots_;
    const auto show = [this, &context](uint64 slots) noexcept {
        slots_ = slots;
        return SetSlots(0, filledSlots_).IsOk() && WaitUntilShown(context) &&
               HasChanged(context, MaterialPreviewMinimumChange);
    };
    const bool isOff = show(0);
    const bool isOn = show(chosen);
    return isOff && isOn;
}

bool MaterialPreview::CaptureSkeletalMesh(const PanelSelfCheckContext& context) noexcept {
    if (assets_ == nullptr) {
        return true;
    }

    const AssetIndex& index = assets_->Service().Index();
    bool isFound = false;
    for (usize at = 0; at < index.Count(); ++at) {
        if (index.At(at).type != ObjectTypeIdOf<SkeletalMesh>()) {
            continue;
        }

        isFound = true;
        Show({.shape = MaterialPreviewShape::Mesh, .mesh = index.At(at).id});
        // 내용이 없는 메시(막 만든 에셋)는 지나친다.
        if (WaitUntilShown(context) && mesh_.Read().bounds.boxExtent.Length() > 0.0) {
            return HasChanged(context, MaterialPreviewMinimumChange) &&
                   context.capture.Execute(MaterialPreviewSkeletalCaptureName);
        }
    }

    return !isFound;
}

bool MaterialPreview::CanSelfCheck(const PanelSelfCheckContext& context) const noexcept {
    return context.drawFrames.IsBound() && context.capture.IsBound() && scene_ &&
           scenes_ != nullptr;
}

bool MaterialPreview::SelfCheckPicture(const PanelSelfCheckContext& context, StringView capture,
                                       bool expectsChange) noexcept {
    return WaitUntilShown(context) && (capture.IsEmpty() || context.capture.Execute(capture)) &&
           HasChanged(context, expectsChange ? MaterialPreviewMinimumChange : 0.0f);
}

bool MaterialPreview::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    if (!CanSelfCheck(context)) {
        return true;
    }

    // 사용자 설정은 건드리지 않는다(Choose가 아니라 Show). 하나라도 틀리면 뒤 단계는 하지 않는다.
    const MaterialPreviewChoice before = choice_;
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "The material preview check failed: {What}", what);
            passed = false;
        }

        return passed;
    };
    const auto showsShape = [&](MaterialPreviewShape shape, StringView capture) noexcept {
        Show({.shape = shape});
        return WaitUntilShown(context) && context.capture.Execute(capture) &&
               HasChanged(context, MaterialPreviewMinimumChange);
    };
    // 첫 비교는 기준 그림을 남긴다.
    (void)(expect(WaitUntilShown(context) && context.capture.Execute(MaterialPreviewCaptureName) &&
                      HasChanged(context, 0.0f),
                  "the preview shows its material") &&
           expect(CaptureLightArrow(context), "turning the light shows its direction") &&
           expect(CaptureToolBarMenu(*viewport_, panel_icons::PreviewScene,
                                     MaterialPreviewMenuCaptureName, context),
                  "the preview scene menu opens") &&
           expect(CheckPostProcessing(context), "post processing changes the picture") &&
           expect(showsShape(MaterialPreviewShape::Cube, MaterialPreviewCubeCaptureName),
                  "the cube shows the material") &&
           expect(CheckSlotToggle(context), "a slot turns the material off and on") &&
           expect(
               showsShape(MaterialPreviewShape::ShaderBall, MaterialPreviewShaderBallCaptureName),
               "the shader ball shows the material") &&
           expect(CaptureSlotMenu(*viewport_, choice_.shape, context),
                  "the slot menu opens over the preview") &&
           expect(CaptureSkeletalMesh(context), "a skeletal mesh shows the material"));
    Show(before);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
