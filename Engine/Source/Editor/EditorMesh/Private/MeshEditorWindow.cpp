#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshEditorWindow.h"

#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMesh/MeshEditorIds.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <Inspector/InspectorView.h>

#include "EditorMeshLog.h"
#include "MeshDetailsLayout.h"
#include "Preview/StaticMeshPreview.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/MeshLodEditing.h>
#include <Object/NativeClass.h>
#include <TextLayout/TextLayoutModel.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiCore/Brush.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 기본 배치다(6.1절·6.7절 4). 정적 메시는 UE v6 계수(viewport 0.7, 오른쪽 기둥 0.25)를 합으로 나눈
// 몫, 스킨 메시는 UE v5의 오른쪽 0.2다(Toolbox·위 묶음 전 — MXD4).
constexpr float StaticMeshEditorDetailsShare = 0.25f / (0.7f + 0.25f);
constexpr float SkeletalMeshEditorDetailsShare = 0.2f;
// Viewport 안내 글의 줄바꿈 폭이다(0 = 칸이 준 폭에서 나눈다 — TextLabel SetLayoutOptions).
constexpr float MeshEditorHintWrapWidth = 0.0f;
// 펼친 빌드 묶음의 self-test 캡처다.
constexpr StringView BuildSettingsCaptureName = "StaticMeshBuildSettings.ppm";

constexpr TextLiteral StaticMeshEditorViewportText =
    Loc("StaticMeshEditor.Tab.Viewport", "Viewport");
constexpr TextLiteral StaticMeshEditorDetailsText = Loc("StaticMeshEditor.Tab.Details", "Details");
// UE Persona 첫 viewport 탭 글이다("Viewport {0}" — 1부터).
constexpr TextLiteral SkeletalMeshEditorViewportText =
    Loc("SkeletalMeshEditor.Tab.Viewport", "Viewport 1");
constexpr TextLiteral SkeletalMeshEditorAssetDetailsText =
    Loc("SkeletalMeshEditor.Tab.AssetDetails", "Asset Details");
constexpr TextLiteral MeshEditorViewportHintText =
    Loc("MeshEditor.Viewport.Hint", "The preview viewport will appear here.");

// 종류별 탭 id·글·배치다.
struct MeshEditorTabs {
    StringView viewport;
    StringView details;
    TextLiteral viewportText;
    TextLiteral detailsText;
    float detailsShare;
};

MeshEditorTabs MeshEditorTabsOf(MeshEditorKind kind) noexcept {
    if (kind == MeshEditorKind::Skeletal) {
        return {SkeletalMeshEditorViewportTab, SkeletalMeshEditorAssetDetailsTab,
                SkeletalMeshEditorViewportText, SkeletalMeshEditorAssetDetailsText,
                SkeletalMeshEditorDetailsShare};
    }

    return {StaticMeshEditorViewportTab, StaticMeshEditorDetailsTab, StaticMeshEditorViewportText,
            StaticMeshEditorDetailsText, StaticMeshEditorDetailsShare};
}

// 탭 하나의 생성기다: 헤더는 탭 이름 레이블, 내용은 미리 만든 요소(닫았다 다시 열어도 같은 요소 —
// 창 내용이 쥔다). lease는 내용 코드를 독 영역이 사는 동안 보존한다(세부 — Inspector).
Result<ui::DockTabSpawner> MakeMeshTabSpawner(Allocator& allocator,
                                              SharedPtr<ui::TextShaper> shaper, TextLiteral title,
                                              SharedPtr<ui::Element> content,
                                              ModuleLease lease = {}) noexcept {
    return ui::DockTabSpawner::TryCreateLambda(
        allocator,
        [shaper = Move(shaper), title, content = Move(content),
         lease = Move(lease)](Allocator& tabAllocator) noexcept -> Result<ui::DockTabViews> {
            auto header = ui::MakeStyledLabel(tabAllocator, shaper, Text(title), ui::FontStyle{});
            if (!header) {
                return Result<ui::DockTabViews>::Failure(header.Error());
            }

            return Result<ui::DockTabViews>::Success(
                {.header = SharedPtr<ui::Element>(header.Value()), .content = content});
        });
}

// element의 조상에 ancestor가 있는지 본다(탭 내용이 독 영역에 붙었는지).
bool MeshEditorIsInside(const ui::Element& element, const ui::Element& ancestor) noexcept {
    for (const ui::Element* at = element.Parent(); at != nullptr; at = at->Parent()) {
        if (at == &ancestor) {
            return true;
        }
    }

    return false;
}

// self-check 실패를 Error 로그로 남기고 조건을 돌려준다.
bool MeshEditorSelfExpect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Mesh editor self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

} // namespace

MeshEditorWindow::MeshEditorWindow(Allocator& allocator) noexcept : allocator_(allocator) {
}

MeshEditorWindow::~MeshEditorWindow() noexcept {
    Release();
}

Result<void> MeshEditorWindow::Build(const MeshEditorWindowArgs& args) noexcept {
    if (args.editor == nullptr || args.extensions == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetEditorArgs& editor = *args.editor;
    if (editor.details.document == nullptr || editor.details.commands == nullptr ||
        editor.details.object.IsNull() || !editor.details.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Details 상태를 먼저 짓고 세부 공장에 인스턴스 배치로 건다(8.2절 2 — 메시 타입).
    auto layout = SharedPtr<MeshDetailsLayout>::TryMake(allocator_, allocator_);
    if (!layout) {
        return Result<void>::Failure(layout.Error());
    }

    if (auto started = layout.Value()->Start({.kind = args.kind,
                                              .document = editor.details.document,
                                              .commands = editor.details.commands,
                                              .mesh = editor.details.object,
                                              .reductionAvailable = IsMeshReductionAvailable()});
        !started) {
        return started;
    }

    released_ = false;
    layout_ = Move(layout.Value());
    instanceLayouts_[0] = {.type = args.kind == MeshEditorKind::Skeletal
                                       ? ObjectTypeIdOf<SkeletalMesh>()
                                       : ObjectTypeIdOf<StaticMesh>(),
                           .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                               layout_.Get(), &MeshDetailsLayout::Customize)};
    AssetDetailsArgs detailsArgs = editor.details;
    detailsArgs.instanceLayouts = Span<const InspectorInstanceLayout>(instanceLayouts_, 1);

    // 세부는 셸 세부 공장(Inspector)이 만든다 — 대상은 메시 객체다(6.7절 1).
    auto details = args.extensions->MakeAssetDetails(detailsArgs);
    if (!details) {
        Release();
        return Result<void>::Failure(details.Error());
    }

    kind_ = args.kind;
    details_ = Move(details.Value());
    Result<void> built = BuildViewport(args);
    if (built) {
        built = BuildDocks(args);
    }

    if (!built) {
        Release();
        return built;
    }

    return Result<void>::Success();
}

Result<void> MeshEditorWindow::BuildViewport(const MeshEditorWindowArgs& args) noexcept {
    if (args.kind != MeshEditorKind::Static) {
        auto hint = MakeViewportHint(args.editor->details.shaper);
        if (!hint) {
            return Result<void>::Failure(hint.Error());
        }

        viewport_ = Move(hint.Value());
        return Result<void>::Success();
    }

    auto preview = UniquePtr<StaticMeshPreview>::TryMake(allocator_, allocator_);
    if (!preview) {
        return Result<void>::Failure(preview.Error());
    }

    if (auto built = preview.Value()->Build(*args.editor); !built) {
        return built;
    }

    preview_ = Move(preview.Value());
    viewport_ = SharedPtr<ui::Element>(preview_->Viewport());
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>>
MeshEditorWindow::MakeViewportHint(const SharedPtr<ui::TextShaper>& shaper) noexcept {
    auto hint =
        ui::MakeStyledLabel(allocator_, shaper, Text(MeshEditorViewportHintText), ui::FontStyle{});
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!hint || !frame) {
        return Result<SharedPtr<ui::Element>>::Failure(!hint ? hint.Error() : frame.Error());
    }

    // 스킨 메시 Viewport 자리 글이다(미리보기는 MX5): 머티리얼 편집기 자리 글과 같은 모양(흐린 색,
    // 가운데 정렬·칸 폭 줄바꿈, 테마 간격 단계만큼 띄움, 투명 brush).
    hint.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    if (auto wrapped = hint.Value()->SetLayoutOptions(MeshEditorHintWrapWidth,
                                                      text::TextAlignment::Center, true);
        !wrapped) {
        return Result<SharedPtr<ui::Element>>::Failure(wrapped.Error());
    }

    const float inset = ui::DefaultStyleMetrics().spacing.xLarge;
    ui::Brush none;
    none.mode = ui::BrushMode::None;
    if (auto built = frame.Value()->Construct({.content = SharedPtr<ui::Element>(hint.Value()),
                                               .brush = none,
                                               .padding = Vec4(inset, inset, inset, inset)});
        !built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    frame.Value()->SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
    return Result<SharedPtr<ui::Element>>::Success(SharedPtr<ui::Element>(frame.Value()));
}

Result<void> MeshEditorWindow::BuildDocks(const MeshEditorWindowArgs& args) noexcept {
    const SharedPtr<ui::TextShaper>& shaper = args.editor->details.shaper;
    const MeshEditorTabs tabs = MeshEditorTabsOf(args.kind);
    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!docks) {
        return Result<void>::Failure(docks.Error());
    }

    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(shaper);
    auto viewportSpawner = MakeMeshTabSpawner(allocator_, shaper, tabs.viewportText, viewport_);
    auto detailsSpawner =
        MakeMeshTabSpawner(allocator_, shaper, tabs.detailsText, details_.element, details_.lease);
    if (!viewportSpawner || !detailsSpawner) {
        return Result<void>::Failure(!viewportSpawner ? viewportSpawner.Error()
                                                      : detailsSpawner.Error());
    }

    Result<void> ready =
        area.RegisterSpawner(tabs.viewport, Text(tabs.viewportText), {}, ui::DockRole::Panel, true,
                             true, Move(viewportSpawner.Value()));
    if (ready) {
        ready = area.RegisterSpawner(tabs.details, Text(tabs.detailsText), {}, ui::DockRole::Panel,
                                     true, true, Move(detailsSpawner.Value()));
    }

    if (ready) {
        ready = area.SetTabIcon(tabs.viewport, panel_icons::Viewport);
    }

    if (ready) {
        ready = area.SetTabIcon(tabs.details, panel_icons::Details);
    }

    // 기본 배치: Viewport가 남은 자리, 세부가 오른쪽 기둥, Viewport 탭 줄 숨김(UE).
    if (ready) {
        ready = area.OpenTab(tabs.viewport);
    }

    if (ready) {
        ready = area.DockAtEdge(tabs.details, ui::DockSide::Right, tabs.detailsShare);
    }

    if (ready) {
        ready = area.SetHideTabWell(tabs.viewport, true);
    }

    if (!ready) {
        return ready;
    }

    docks_ = Move(docks.Value());
    return Result<void>::Success();
}

bool MeshEditorWindow::HasUnapplied() const noexcept {
    return layout_ && layout_->HasUnapplied();
}

Result<void> MeshEditorWindow::AskBeforeClose(AssetEditorCloseReply&& reply) noexcept {
    if (!layout_ || !docks_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return layout_->AskBeforeClose(*docks_, Move(reply));
}

bool MeshEditorWindow::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    if (!MeshEditorSelfExpect(docks_ && details_.element && viewport_,
                              "the window has its dock area and tab contents", passed)) {
        return false;
    }

    const MeshEditorTabs tabs = MeshEditorTabsOf(kind_);
    const ui::DockManager& area = *docks_;
    MeshEditorSelfExpect(area.IsOpen(tabs.viewport) && area.IsOpen(tabs.details),
                         "the viewport and details tabs are open", passed);
    MeshEditorSelfExpect(area.IsTabWellHidden(tabs.viewport), "the viewport tab well is hidden",
                         passed);
    MeshEditorSelfExpect(MeshEditorIsInside(*details_.element, area),
                         "the details tab shows the asset details", passed);
    MeshEditorSelfExpect(MeshEditorIsInside(*viewport_, area), "the viewport tab shows its content",
                         passed);
    // 버려도 되는 프로젝트의 메시는 비어 있다 — 미리보기 그림은 엔진 메시 창이 본다.
    if (preview_ && !context.scratchProject) {
        MeshEditorSelfExpect(preview_->SelfCheck(context), "the preview shows the mesh", passed);
    }

    if (context.scratchProject && kind_ == MeshEditorKind::Static) {
        passed = SelfCheckBuildSettings(context) && passed;
    }

    return passed;
}

bool MeshEditorWindow::SelfCheckBuildSettings(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    auto* view = ui::ElementCast<InspectorView>(details_.element.Get());
    if (!MeshEditorSelfExpect(layout_ && view != nullptr && context.drawFrames.IsBound(),
                              "the build settings check has the details view", passed) ||
        !MeshEditorSelfExpect(layout_->AddSourceLod() && context.drawFrames.Execute(),
                              "the empty mesh gets a source LOD", passed)) {
        return false;
    }

    const uint64 group = view->FindField("StaticMesh/LOD0/BuildSettings").Key();
    MeshEditorSelfExpect(group != 0 && view->Grid() != nullptr &&
                             view->Grid()->SetExpanded(group, true).IsOk() &&
                             context.drawFrames.Execute(),
                         "LOD 0 shows its build settings", passed);
    if (context.capture.IsBound()) {
        MeshEditorSelfExpect(context.capture.Execute(BuildSettingsCaptureName),
                             "the build settings capture is written", passed);
    }

    const MeshBuildSettings* build = layout_->FindBuild(0);
    if (MeshEditorSelfExpect(build != nullptr, "LOD 0 has build settings", passed)) {
        MeshBuildSettings next = *build;
        next.recomputeNormals = !next.recomputeNormals;
        MeshEditorSelfExpect(layout_->StageBuild(0, next) && HasUnapplied(),
                             "a changed build setting waits for Apply Changes", passed);
    }

    return passed;
}

void MeshEditorWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    if (preview_) {
        preview_->Release();
    }

    if (details_.release.IsBound()) {
        Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    // 세부 내용이 먼저, 상태 객체가 뒤다(29장 ST6d4 "인스턴스 배치").
    if (const SharedPtr<MeshDetailsLayout> layout = Move(layout_)) {
        layout->Release();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
