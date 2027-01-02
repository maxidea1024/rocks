#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshEditorWindow.h"

#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ToolBarMenuCheck.h>
#include <EditorFramework/Shell/ShellHostProfile.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMesh/MeshEditorIds.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/PreviewSceneSettings.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <Inspector/InspectorView.h>

#include "Clothing/ClothMotionSelfCheck.h"
#include "Clothing/ClothingSelfCheck.h"
#include "Clothing/ClothingTab.h"
#include "Clothing/Paint/ClothPaintSelfCheck.h"
#include "Clothing/Paint/ClothPaintViewportTool.h"
#include "Collision/CollisionSelfCheck.h"
#include "Collision/ConvexDecompositionTab.h"
#include "Collision/MeshCollisionTools.h"
#include "EditorMeshLog.h"
#include "Extensions/MeshEditorExtensionRegistry.h"
#include "Extensions/MeshEditorWindowHost.h"
#include "MeshDetailsLayout.h"
#include "MeshLodImport.h"
#include "SkeletalContentImport.h"
#include "Preview/MeshPreview.h"
#include "Preview/MeshSectionBounds.h"
#include "Preview/MeshSectionMenu.h"
#include "Preview/MeshSectionSelfCheck.h"
#include "Sockets/MeshSocketEditing.h"
#include "Curves/CurveInfoSelfCheck.h"
#include "Curves/CurveInfoState.h"
#include "Curves/MeshCurveTools.h"
#include "FindReplace/NameFindSelfCheck.h"
#include "FindReplace/NameFindTab.h"
#include "Morphs/MeshMorphTools.h"
#include "Morphs/MorphTargetSelfCheck.h"
#include "RelatedAssets/MeshRelatedAssets.h"
#include "Skeleton/MeshSkeletonTools.h"
#include "Skeleton/PreviewSkeletonReader.h"
#include "Skeleton/SkeletalMeshViewCommands.h"
#include "Skeleton/SkeletalMeshViewTool.h"
#include "Skeleton/SkeletonSelfCheck.h"
#include "Sockets/MeshSocketTools.h"
#include "Sockets/SocketManagerTab.h"
#include "Sockets/SocketSelfCheck.h"
#include "Viewport/MeshMaskReader.h"
#include "Viewport/MeshMaterialMasks.h"
#include "Viewport/PreviewMeshReader.h"
#include "Viewport/StaticMeshViewCommands.h"
#include "Viewport/StaticMeshViewSelfCheck.h"
#include "Viewport/StaticMeshUvRemoval.h"
#include "Viewport/StaticMeshViewState.h"
#include "Viewport/StaticMeshViewTool.h"

#include <AssetDatabase/AssetSourceRoots.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Core/Text/NamePool.h>
#include <Localization/Loc.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/MeshLodEditing.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <PlatformWindow/Clipboard.h>
#include <SkeletonView/RelatedAssetBar.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 기본 배치다(6.1절·6.7절 4). 정적 메시는 UE v6 계수(viewport 0.7, 오른쪽 기둥 0.25)를 합으로 나눈
// 몫이다. 스킨 메시도 같은 몫이다(UE v5는 0.2 — 기본 창 폭에서는 슬롯·LOD 줄이 잘린다, MXD4).
constexpr float StaticMeshEditorDetailsShare = 0.25f / (0.7f + 0.25f);
constexpr float SkeletalMeshEditorDetailsShare = StaticMeshEditorDetailsShare;
// 스킨 메시의 오른쪽 기둥에서 위 묶음의 몫이다.
constexpr float SkeletalMeshEditorTreeShare = 0.5f;
// 펼친 빌드 묶음의 self-test 캡처다.
constexpr StringView BuildSettingsCaptureName = "StaticMeshBuildSettings.ppm";
// 펼친 축소 묶음과 Polyte Settings 범주의 self-test 캡처다.
constexpr StringView ReductionSettingsCaptureName = "StaticMeshReductionSettings.ppm";
constexpr StringView PolyteSettingsCaptureName = "StaticMeshPolyteSettings.ppm";
constexpr StringView SkeletalReductionCaptureName = "SkeletalMeshReductionSettings.ppm";
// 펼친 LOD Import 콤보와 LOD를 임포트한 뒤의 self-test 캡처다.
constexpr StringView LodImportMenuCaptureName = "StaticMeshLodImportMenu.ppm";
constexpr StringView LodImportedCaptureName = "StaticMeshLodImported.ppm";
// 임포트한 LOD의 섹션 묶음을 펼친 self-test 캡처다.
constexpr StringView LodSectionsCaptureName = "StaticMeshLodSections.ppm";
// 미리보기 툴바의 펼친 LOD 메뉴다.
constexpr StringView StaticPreviewLodMenuCaptureName = "StaticMeshPreviewLodMenu.ppm";
constexpr StringView SkeletalPreviewLodMenuCaptureName = "SkeletalMeshPreviewLodMenu.ppm";
// 앞으로 나온 Preview Scene Settings 탭이다.
constexpr StringView PreviewSceneCaptureName = "PreviewSceneSettings.ppm";
// self-test가 따로 읽은 형상의 파일로 적는 이름이다(파일은 없다).
constexpr StringView GeometrySourceName = "SourceArt/SelfTestGeometry.gltf";
// self-test가 프로젝트 폴더에 만들어 임포트하는 삼각형 하나다(버퍼는 파일 안에 있다).
constexpr StringView LodImportSourceName = "/SelfTestLod.gltf";
constexpr StringView LodImportSource =
    R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
    R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],)"
    R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",)"
    R"("min":[0,0,0],"max":[1,1,0]}],"bufferViews":[{"buffer":0,"byteLength":36}],)"
    R"("buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,)"
    R"(AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]})";

constexpr TextLiteral StaticMeshEditorViewportText =
    Loc("StaticMeshEditor.Tab.Viewport", "Viewport");
constexpr TextLiteral StaticMeshEditorDetailsText = Loc("StaticMeshEditor.Tab.Details", "Details");
// UE Persona 첫 viewport 탭 글이다("Viewport {0}" — 1부터).
constexpr TextLiteral SkeletalMeshEditorViewportText =
    Loc("SkeletalMeshEditor.Tab.Viewport", "Viewport 1");
constexpr TextLiteral SkeletalMeshEditorAssetDetailsText =
    Loc("SkeletalMeshEditor.Tab.AssetDetails", "Asset Details");
constexpr TextLiteral SkeletalMeshEditorClothingText =
    Loc("SkeletalMeshEditor.Tab.Clothing", "Clothing");
constexpr TextLiteral SkeletalMeshEditorDetailsText =
    Loc("SkeletalMeshEditor.Tab.Details", "Details");
constexpr TextLiteral SkeletalMeshEditorMorphTargetsText =
    Loc("SkeletalMeshEditor.Tab.MorphTargets", "Morph Target Previewer");
constexpr TextLiteral SkeletalMeshEditorAnimCurvesText =
    Loc("SkeletalMeshEditor.Tab.AnimCurves", "Anim Curves");
constexpr TextLiteral SkeletalMeshEditorFindReplaceText =
    Loc("SkeletalMeshEditor.Tab.FindReplace", "Find/Replace");
constexpr TextLiteral SkeletalMeshEditorSkeletonTreeText =
    Loc("SkeletalMeshEditor.Tab.SkeletonTree", "Skeleton Tree");
constexpr TextLiteral StaticMeshEditorConvexDecompositionText =
    Loc("StaticMeshEditor.Tab.ConvexDecomposition", "Convex Decomposition");
constexpr TextLiteral StaticMeshEditorSocketManagerText =
    Loc("StaticMeshEditor.Tab.SocketManager", "Socket Manager");

// 종류별 탭 id·글·배치다.
struct MeshEditorTabs {
    StringView viewport;
    StringView details;
    StringView previewScene;
    TextLiteral viewportText;
    TextLiteral detailsText;
    float detailsShare;
};

MeshEditorTabs MeshEditorTabsOf(MeshEditorKind kind) noexcept {
    if (kind == MeshEditorKind::Skeletal) {
        return {SkeletalMeshEditorViewportTab,      SkeletalMeshEditorAssetDetailsTab,
                SkeletalMeshEditorPreviewSceneTab,  SkeletalMeshEditorViewportText,
                SkeletalMeshEditorAssetDetailsText, SkeletalMeshEditorDetailsShare};
    }

    return {StaticMeshEditorViewportTab,     StaticMeshEditorDetailsTab,
            StaticMeshEditorPreviewSceneTab, StaticMeshEditorViewportText,
            StaticMeshEditorDetailsText,     StaticMeshEditorDetailsShare};
}

// 세부의 field 행을 보이게 하고 name으로 찍는다. 화면 밖의 행은 요소가 없으므로 그 행으로 스크롤한
// 뒤 강조를 지운다.
bool CaptureField(const PanelSelfCheckContext& context, InspectorView& view, StringView field,
                  StringView name) noexcept {
    const uint64 key = view.FindField(field).Key();
    ui::PropertyGrid* grid = view.Grid();
    return key != 0 && grid != nullptr && grid->HighlightItem(key).IsOk() &&
           context.drawFrames.Execute() && grid->HighlightItem(0).IsOk() &&
           context.drawFrames.Execute() &&
           (!context.capture.IsBound() || context.capture.Execute(name));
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

// root 아래(자기 포함)에 글이 text인 라벨이 있는지다.
bool ShowsSelfCheckText(const ui::Element* root, StringView text) noexcept {
    if (root == nullptr) {
        return false;
    }

    if (const auto* label = ui::ElementCast<ui::TextLabel>(root);
        label != nullptr && label->GetText() == text) {
        return true;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (ShowsSelfCheckText(root->ChildAt(index), text)) {
            return true;
        }
    }

    return false;
}

// root 아래에서 처음 만나는 콤보다(text를 주면 그 글을 보이는 첫 콤보, 없으면 null).
ui::ComboButton* FindSelfCheckCombo(ui::Element* root, StringView text = {}) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* combo = ui::ElementCast<ui::ComboButton>(root);
        combo != nullptr && (text.IsEmpty() || ShowsSelfCheckText(combo, text))) {
        return combo;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (ui::ComboButton* found = FindSelfCheckCombo(root->ChildAt(index), text);
            found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

// root 아래에서 글이 text인 툴바 콤보다(없으면 null).
ui::ToolBarComboButton* FindSelfCheckToolCombo(ui::Element* root, StringView text) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* combo = ui::ElementCast<ui::ToolBarComboButton>(root);
        combo != nullptr && ShowsSelfCheckText(combo, text)) {
        return combo;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (auto* found = FindSelfCheckToolCombo(root->ChildAt(index), text); found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

bool WriteSelfCheckFile(StringView path, StringView text) noexcept {
    platform::File file;
    if (!file.Open(platform::PhysicalFileSystem(), path.Data(), path.ByteCount(),
                   platform::FileOpenMode::CreateAlways)) {
        return false;
    }

    const bool written = static_cast<bool>(
        file.WriteAll(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()).status);
    return static_cast<bool>(file.Close()) && written;
}

// tab의 내용을 처음 열 때 만드는 탭 생성기다. 생성기가 tab을 함께 쥔다.
template <class Tab>
Result<ui::DockTabSpawner>
MakeLazyTabSpawner(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper, TextLiteral title,
                   const SharedPtr<Tab>& tab) noexcept {
    return ui::DockTabSpawner::TryCreateLambda(
        allocator, [tab, shaper, title](Allocator& views) noexcept -> Result<ui::DockTabViews> {
            auto header = ui::MakeDockTabLabel(views, shaper, Text(title));
            auto content = tab->Content();
            if (!header || !content) {
                return Result<ui::DockTabViews>::Failure(!header ? header.Error()
                                                                 : content.Error());
            }

            return Result<ui::DockTabViews>::Success(
                {.header = SharedPtr<ui::Element>(header.Value()), .content = content.Value()});
        });
}

// 내용을 처음 열 때 만드는 탭을 아이콘과 함께 등록한다.
template <class Tab>
Result<void> RegisterLazyTab(Allocator& allocator, ui::DockManager& area,
                             const SharedPtr<ui::TextShaper>& shaper, StringView id,
                             TextLiteral title, ui::VectorImageKey icon,
                             const SharedPtr<Tab>& tab) noexcept {
    auto spawner = MakeLazyTabSpawner(allocator, shaper, title, tab);
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    if (auto registered = area.RegisterSpawner(id, Text(title), {}, ui::DockRole::Panel, true, true,
                                               Move(spawner.Value()));
        !registered) {
        return registered;
    }

    return area.SetTabIcon(id, icon);
}

} // namespace

MeshEditorWindow::MeshEditorWindow(Allocator& allocator) noexcept
    : allocator_(allocator), previewState_(allocator), extensions_(allocator),
      materialViews_(allocator) {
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

    auto lodImport = SharedPtr<MeshLodImport>::TryMake(allocator_, allocator_);
    if (!lodImport) {
        return Result<void>::Failure(lodImport.Error());
    }

    assets_ = editor.details.assets;
    document_ = editor.details.document;
    mesh_ = editor.details.object;
    if (auto started = lodImport.Value()->Start({.kind = args.kind,
                                                 .document = editor.details.document,
                                                 .commands = editor.details.commands,
                                                 .mesh = editor.details.object,
                                                 .assets = editor.details.assets,
                                                 .readers = args.readers,
                                                 .window = editor.window,
                                                 .extensions = &extensions_});
        !started) {
        return started;
    }

    // Details 상태를 먼저 짓고 세부 공장에 인스턴스 배치로 건다(8.2절 2 — 메시 타입).
    auto layout = SharedPtr<MeshDetailsLayout>::TryMake(allocator_, allocator_);
    if (!layout) {
        return Result<void>::Failure(layout.Error());
    }

    if (auto started =
            layout.Value()->Start({.kind = args.kind,
                                   .document = editor.details.document,
                                   .commands = editor.details.commands,
                                   .mesh = editor.details.object,
                                   .reductionAvailable = args.kind == MeshEditorKind::Skeletal
                                                             ? IsSkeletalMeshReductionAvailable()
                                                             : IsStaticMeshReductionAvailable(),
                                   .lodImport = lodImport.Value().Get(),
                                   .window = editor.window,
                                   .preview = &previewState_,
                                   .extensions = &extensions_});
        !started) {
        return started;
    }

    if (editor.hostProfile != nullptr) {
        layout.Value()->SetProfileReader(MeshDetailsLayout::ProfileReader::CreateLambda(
            [host = editor.hostProfile](TargetProfile& profile) noexcept {
                return host->ReadProfile(profile);
            }));
    }

    released_ = false;
    reimport_ = editor.reimport;
    lodImport_ = Move(lodImport.Value());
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

    if (built && args.kind == MeshEditorKind::Skeletal) {
        built = StartContentImport(args);
    }

    if (built && args.kind == MeshEditorKind::Skeletal) {
        built = StartSectionMenu(args);
    }

    if (built && args.kind == MeshEditorKind::Skeletal) {
        built = StartClothPaint(args);
    }

    if (built && args.kind == MeshEditorKind::Skeletal) {
        built = StartSkeletalView(args);
    }

    if (built && args.kind == MeshEditorKind::Skeletal) {
        built = StartExtensions(args);
    }

    if (built && args.kind == MeshEditorKind::Skeletal) {
        auto related = MakeMeshRelatedAssets(allocator_, editor, args.relatedAssets);
        if (related) {
            relatedAssets_ = Move(related.Value());
        } else {
            built = Result<void>::Failure(related.Error());
        }
    }

    if (built && args.kind == MeshEditorKind::Static) {
        built = StartStaticView(args);
    }

    if (!built) {
        Release();
        return built;
    }

    // 파일 물음은 창 안의 요소에서 연다.
    lodImport_->SetElement(SharedPtr<ui::Element>(docks_));
    return Result<void>::Success();
}

Result<void> MeshEditorWindow::StartContentImport(const MeshEditorWindowArgs& args) noexcept {
    auto made = SharedPtr<SkeletalContentImport>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const AssetEditorArgs& editor = *args.editor;
    contentImport_ = Move(made.Value());
    contentImport_->SetElement(SharedPtr<ui::Element>(docks_));
    return contentImport_->Start({.document = editor.details.document,
                                  .commands = editor.details.commands,
                                  .mesh = editor.details.object,
                                  .assets = editor.details.assets,
                                  .readers = args.readers,
                                  .window = editor.window,
                                  .reimport = editor.reimport});
}

Result<void> MeshEditorWindow::BuildViewport(const MeshEditorWindowArgs& args) noexcept {
    auto preview = UniquePtr<MeshPreview>::TryMake(allocator_, allocator_);
    if (!preview) {
        return Result<void>::Failure(preview.Error());
    }

    if (auto built = preview.Value()->Build(*args.editor, args.kind, previewState_, args.viewports);
        !built) {
        return built;
    }

    if (args.kind == MeshEditorKind::Skeletal) {
        auto bounds = UniquePtr<MeshSectionBounds>::TryMake(allocator_, allocator_);
        if (!bounds) {
            return Result<void>::Failure(bounds.Error());
        }

        sectionBounds_ = Move(bounds.Value());
        const AssetDetailsArgs& details = args.editor->details;
        sectionBounds_->Start(*details.document, *details.commands, details.object);
        preview.Value()->SetSectionBounds(MeshPreview::SectionBounds::CreateLambda(
            [bounds = sectionBounds_.Get()](MeshSectionRef section) noexcept {
                return bounds->Find(section);
            }));
    } else {
        layout_->SetBuiltLodsCurrent(MakeBuiltLodsCurrent(*args.editor));
        preview.Value()->SetStaticMeshShown(
            MeshPreview::StaticMeshShown::CreateRaw(this, &MeshEditorWindow::OnStaticMeshShown));
    }

    preview_ = Move(preview.Value());
    viewport_ = SharedPtr<ui::Element>(preview_->Viewport());
    return Result<void>::Success();
}

Delegate<bool()> MeshEditorWindow::MakeBuiltLodsCurrent(const AssetEditorArgs& editor) noexcept {
    const AssetDocument* const asset = editor.details.document->AsAssetDocument();
    if (asset == nullptr || editor.details.assets == nullptr) {
        return {};
    }

    return Delegate<bool()>::CreateLambda([edits = editor.appliedEdits,
                                           assets = editor.details.assets,
                                           id = asset->GetAssetId()]() noexcept {
        const AssetShownState shown =
            edits != nullptr ? edits->ShownState(id) : AssetShownState::SavedOnly;
        if (shown != AssetShownState::SavedOnly) {
            return shown == AssetShownState::Current;
        }

        // 화면이 저장된 파일이다. 저장하지 않은 변경이 있으면 다른 메시의 크기다.
        const EditorPackageInfo* const package = assets->Packages().Find(id);
        return package != nullptr && !package->dirty;
    });
}

void MeshEditorWindow::OnStaticMeshShown(const PreviewStaticMesh& mesh) noexcept {
    if (!layout_) {
        return;
    }

    Array<MeshDetailsLayout::BuiltLod> built(allocator_);
    for (const StaticMeshRenderLod& lod : mesh.value.renderData.lods) {
        MeshDetailsLayout::BuiltLod one{.vertices = lod.vertexCount, .screenSize = lod.screenSize};
        for (const MeshRenderSection& section : lod.sections) {
            one.triangles += section.triangleCount;
        }

        if (auto added = built.TryPushBack(one); !added) {
            Log::Warning(LogEditorMesh, "The LOD sizes could not be shown ({Error})",
                         ErrorCodeName(added.Error()));
            built.Clear();
            break;
        }
    }

    layout_->SetBuiltLods(built.View());
}

void MeshEditorWindow::UpdateMaterialViews() noexcept {
    EditorPreviewScene* const scene = preview_->Scene();
    if (!viewTool_ || scene == nullptr) {
        return;
    }

    EditorViewportView& view = preview_->Viewport()->View();
    const bool vertexColors = viewTool_->Views().IsShown(StaticMeshView::VertexColors);
    scene->SetBackdropHidden(vertexColors);
    view.SetUnlitOverride(vertexColors);

    MeshMaterialView shown = MeshMaterialView::None;
    if (vertexColors) {
        shown = MeshMaterialView::VertexColors;
    } else if (viewTool_->Views().IsShown(StaticMeshView::MaterialMasks)) {
        shown = MeshMaterialView::Masks;
    }

    MeshMaterialTarget target{.component = preview_->Component()};
    if (shown != MeshMaterialView::None) {
        // 로드 전이면 메시가 비어 있고, 다음 프레임에 다시 본다.
        (void)preview_->VisitStaticMesh(MeshPreview::StaticMeshVisitor::CreateLambda(
            [&target](const PreviewStaticMesh& mesh) noexcept {
                target.mesh = mesh.handle;
                target.slots = mesh.value.materialSlots.Size();
                return Result<void>::Success();
            }));
    }

    const auto readMasks =
        MeshMaterialViews::ReadMasks::CreateLambda([this](MeshMaterialMasks& out) noexcept {
            return preview_->VisitStaticMesh(MeshPreview::StaticMeshVisitor::CreateLambda(
                [&out](const PreviewStaticMesh& mesh) noexcept {
                    return ReadMeshMaterialMasks(mesh, out);
                }));
        });
    if (materialViews_.Update(scene->GetWorld(), target, shown, readMasks)) {
        view.RequestRedraw();
    }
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
    auto viewportSpawner = ui::MakeDockTabSpawner(allocator_, shaper, tabs.viewportText, viewport_);
    auto detailsSpawner = ui::MakeDockTabSpawner(allocator_, shaper, tabs.detailsText,
                                                 details_.element, details_.lease);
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

    if (ready && args.kind == MeshEditorKind::Skeletal) {
        ready = RegisterClothing(args, area);
        if (ready) {
            ready = RegisterCurves(args, area);
        }

        if (ready) {
            ready = RegisterSkeleton(args, area);
        }

        if (ready) {
            ready = RegisterMorphTargets(args, area);
        }

        if (ready && args.editor->details.assets != nullptr) {
            ready = RegisterNameFind(args, area);
        }
    }

    const bool collides = args.kind == MeshEditorKind::Static && args.collisionWorker != nullptr &&
                          args.editor->details.assets != nullptr;
    if (ready && collides) {
        ready = RegisterCollision(args, area);
    }

    if (ready && args.kind == MeshEditorKind::Static) {
        ready = RegisterSockets(args, area);
    }

    if (ready && args.viewports != nullptr) {
        ready = RegisterPreviewScene(args, area);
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

    // Skeleton Tree는 오른쪽 기둥의 위 묶음이다(17.4절 1).
    if (ready && skeleton_) {
        ready = area.Dock(SkeletalMeshEditorSkeletonTreeTab, tabs.details, ui::DockSide::Top,
                          SkeletalMeshEditorTreeShare);
    }

    // Morph Target Previewer는 Skeleton Tree의 뒤쪽 탭이다(17.10절 1).
    if (ready && morphs_) {
        ready = area.Dock(SkeletalMeshEditorMorphTargetsTab, SkeletalMeshEditorSkeletonTreeTab,
                          ui::DockSide::Center);
    }

    // Anim Curves는 그 뒤의 탭이다(17.11절 MX9g2 1).
    if (ready && curves_) {
        ready = area.Dock(SkeletalMeshEditorAnimCurvesTab, SkeletalMeshEditorSkeletonTreeTab,
                          ui::DockSide::Center);
    }

    if (ready && skeleton_) {
        ready = area.ActivateTab(SkeletalMeshEditorSkeletonTreeTab);
    }

    // 고른 본과 소켓의 값은 에셋 세부의 뒤쪽 탭이다(17.8절 1).
    if (ready && skeleton_) {
        ready = area.Dock(SkeletalMeshEditorDetailsTab, tabs.details, ui::DockSide::Center);
        if (ready) {
            ready = area.ActivateTab(tabs.details);
        }
    }

    // 미리보기 설정은 세부와 같은 묶음이다. 스킨 메시는 그 뒤쪽 탭으로 열려 있고, 정적 메시는 닫혀
    // 있다(13.7절 1).
    if (ready && previewScene_ && args.kind == MeshEditorKind::Skeletal) {
        ready = area.Dock(tabs.previewScene, tabs.details, ui::DockSide::Center);
        if (ready) {
            ready = area.ActivateTab(tabs.details);
        }
    } else if (ready && previewScene_) {
        ready = area.SetClosedPlace(tabs.previewScene, tabs.details, ui::DockSide::Center);
    }

    // Clothing 탭은 자리를 두지 않아 새 창에 열린다(12.5절 1 — UE와 같다).

    // Find/Replace 탭은 viewport 아래에 열린다(17.12절 MX9h2 1).
    if (ready && nameFind_) {
        constexpr float FindReplaceShare = 0.4f;
        ready = area.SetClosedPlace(SkeletalMeshEditorFindReplaceTab, tabs.viewport,
                                    ui::DockSide::Bottom, FindReplaceShare);
    }

    // Socket Manager는 세부의 뒤쪽 탭으로 열려 있다(16.5절 2).
    if (ready && sockets_) {
        ready = area.Dock(StaticMeshEditorSocketManagerTab, tabs.details, ui::DockSide::Center);
        if (ready) {
            ready = area.ActivateTab(tabs.details);
        }
    }

    // Convex Decomposition 탭은 세부 아래에 열린다(16.4절 12 — UE도 세부 밑의 따로 된 묶음이다).
    if (ready && collision_) {
        constexpr float DecompositionShare = 0.3f;
        ready = area.SetClosedPlace(StaticMeshEditorConvexDecompositionTab, tabs.details,
                                    ui::DockSide::Bottom, DecompositionShare);
    }

    if (!ready) {
        return ready;
    }

    docks_ = Move(docks.Value());
    if (collision_) {
        collision_->SetDocks(docks_);
    }

    if (sockets_) {
        sockets_->SetDocks(docks_);
    }

    if (skeleton_) {
        skeleton_->SetDocks(docks_);
    }

    if (morphs_) {
        morphs_->SetDocks(docks_);
    }

    if (previewScene_ && preview_ && preview_->Viewport()) {
        ConnectPreviewSceneTab(*preview_->Viewport(), docks_, tabs.previewScene);
    }

    return Result<void>::Success();
}

Result<void> MeshEditorWindow::RegisterClothing(const MeshEditorWindowArgs& args,
                                                ui::DockManager& area) noexcept {
    const AssetEditorArgs& editor = *args.editor;
    auto made = SharedPtr<ClothingTab>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto started = made.Value()->Start({.details = editor.details,
                                            .extensions = args.extensions,
                                            .window = editor.window,
                                            .commands = args.commands,
                                            .paint = args.settingsServices,
                                            .settings = editor.preview.settings});
        !started) {
        return started;
    }

    auto spawner = ui::DockTabSpawner::TryCreateLambda(
        allocator_,
        [clothing = made.Value(), shaper = editor.details.shaper](
            Allocator& allocator) noexcept -> Result<ui::DockTabViews> {
            auto header =
                ui::MakeDockTabLabel(allocator, shaper, Text(SkeletalMeshEditorClothingText));
            auto content = clothing->Content();
            if (!header || !content) {
                return Result<ui::DockTabViews>::Failure(!header ? header.Error()
                                                                 : content.Error());
            }

            return Result<ui::DockTabViews>::Success(
                {.header = SharedPtr<ui::Element>(header.Value()), .content = content.Value()});
        });
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    clothing_ = Move(made.Value());
    if (auto added = area.RegisterSpawner(SkeletalMeshEditorClothingTab,
                                          Text(SkeletalMeshEditorClothingText), {},
                                          ui::DockRole::Panel, true, true, Move(spawner.Value()));
        !added) {
        return added;
    }

    return area.SetTabIcon(SkeletalMeshEditorClothingTab, panel_icons::Clothing);
}

Result<void> MeshEditorWindow::RegisterCurves(const MeshEditorWindowArgs& args,
                                              ui::DockManager& area) noexcept {
    auto made = UniquePtr<MeshCurveTools>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const AssetEditorArgs& editor = *args.editor;
    EditorAssetSession* const assets = editor.details.assets;
    // RegisterNameFind와 같은 조건이다.
    Delegate<void(Name)> findUses;
    if (assets != nullptr) {
        findUses = Delegate<void(Name)>::CreateRaw(this, &MeshEditorWindow::FindCurveUses);
    }

    if (auto started =
            made.Value()->Start({.document = editor.details.document,
                                 .owner = editor.details.object,
                                 .shaper = editor.details.shaper,
                                 .packages = assets != nullptr ? &assets->Packages() : nullptr,
                                 .commands = args.commands,
                                 .window = editor.window,
                                 .findUses = Move(findUses)});
        !started) {
        return started;
    }

    curves_ = Move(made.Value());
    return RegisterLazyTab(allocator_, area, editor.details.shaper, SkeletalMeshEditorAnimCurvesTab,
                           SkeletalMeshEditorAnimCurvesText, panel_icons::AnimCurves,
                           curves_->Tab());
}

Result<void> MeshEditorWindow::RegisterNameFind(const MeshEditorWindowArgs& args,
                                                ui::DockManager& area) noexcept {
    auto made = SharedPtr<NameFindTab>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const AssetDetailsArgs& details = args.editor->details;
    auto started = made.Value()->Start(
        {.packages = &details.assets->Packages(),
         .ui = {.shaper = details.shaper,
                .platform = {.readClipboardText = &platform::ReadClipboardText,
                             .writeClipboardText = &platform::WriteClipboardText},
                .fontSize = ui::NormalFontSize,
                .assets = {.assets = details.assets,
                           .browsing = details.browsing,
                           .kinds = details.kinds}},
         .history = &details.document->History(),
         .parameters = args.materialParameters,
         .window = args.editor->window,
         .extensions = &extensions_});
    if (!started) {
        return started;
    }

    nameFind_ = Move(made.Value());
    return RegisterLazyTab(allocator_, area, details.shaper, SkeletalMeshEditorFindReplaceTab,
                           SkeletalMeshEditorFindReplaceText, panel_icons::FindResults, nameFind_);
}

Result<void> MeshEditorWindow::RegisterSkeleton(const MeshEditorWindowArgs& args,
                                                ui::DockManager& area) noexcept {
    auto made = UniquePtr<MeshSkeletonTools>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const AssetEditorArgs& editor = *args.editor;
    NamePool* const names = editor.details.document->History().Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto source = SharedPtr<PreviewSkeletonReader>::TryMake(allocator_, *preview_, *names);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    // 칠하기는 기준 자세의 천을 보인다.
    auto paused = Delegate<bool()>::CreateLambda(
        [this]() noexcept { return paintTool_ && paintTool_->BlocksPicking(); });
    EditorAssetSession* const assets = editor.details.assets;
    if (auto started =
            made.Value()->Start({.document = editor.details.document,
                                 .mesh = editor.details.object,
                                 .shaper = editor.details.shaper,
                                 .config = editor.preview.settings,
                                 .services = args.settingsServices,
                                 .packages = assets != nullptr ? &assets->Packages() : nullptr,
                                 .commands = args.commands,
                                 .editCommands = editor.details.commands,
                                 .window = editor.window,
                                 .poseSource = SharedPtr<SkeletonPoseSource>(source.Value()),
                                 .posePaused = Move(paused),
                                 .editsBlocked = Delegate<bool()>::CreateRaw(
                                     &extensions_, &MeshEditorExtensions::IsToolActive),
                                 .curves = curves_->State(),
                                 .curveEdits = curves_->Edits()});
        !started) {
        return started;
    }

    skeleton_ = Move(made.Value());
    preview_->SetSkinnedLodShown(MeshPreview::SkinnedLodShown::CreateLambda(
        [this](const SkinnedMeshShared& mesh, uint32 lod) noexcept {
            skeleton_->ShowLod(mesh, lod);
            if (morphs_ && !holdsMorphMesh_) {
                morphs_->ShowMesh(mesh);
            }
        }));
    preview_->SetBonePose(
        MeshPreview::BonePose::CreateRaw(skeleton_.Get(), &MeshSkeletonTools::WritePose));
    preview_->SetSkeletalPoseShown(
        MeshPreview::SkeletalPoseShown::CreateRaw(skeleton_.Get(), &MeshSkeletonTools::ShowPose));
    if (auto registered = RegisterLazyTab(
            allocator_, area, editor.details.shaper, SkeletalMeshEditorSkeletonTreeTab,
            SkeletalMeshEditorSkeletonTreeText, panel_icons::SkeletonTree, skeleton_->Tab());
        !registered) {
        return registered;
    }

    return RegisterLazyTab(allocator_, area, editor.details.shaper, SkeletalMeshEditorDetailsTab,
                           SkeletalMeshEditorDetailsText, panel_icons::Details,
                           skeleton_->DetailsTab());
}

Result<void> MeshEditorWindow::RegisterMorphTargets(const MeshEditorWindowArgs& args,
                                                    ui::DockManager& area) noexcept {
    auto made = UniquePtr<MeshMorphTools>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const AssetEditorArgs& editor = *args.editor;
    if (auto started =
            made.Value()->Start({.document = editor.details.document,
                                 .mesh = editor.details.object,
                                 .assets = editor.details.assets,
                                 .commands = args.commands,
                                 .editCommands = editor.details.commands,
                                 .readers = args.readers,
                                 .window = editor.window,
                                 .shaper = editor.details.shaper,
                                 .extensions = &extensions_,
                                 .requestRedraw = Delegate<void()>::CreateLambda([this]() noexcept {
                                     // Realtime이 꺼져도 새 가중치를 그린다.
                                     preview_->Viewport()->View().RequestRedraw();
                                 })});
        !started) {
        return started;
    }

    morphs_ = Move(made.Value());
    preview_->SetMorphWeights(
        MeshPreview::MorphWeights::CreateRaw(morphs_.Get(), &MeshMorphTools::Write));
    return RegisterLazyTab(allocator_, area, editor.details.shaper,
                           SkeletalMeshEditorMorphTargetsTab, SkeletalMeshEditorMorphTargetsText,
                           panel_icons::MorphTargets, morphs_->Tab());
}

Result<void> MeshEditorWindow::StartSectionMenu(const MeshEditorWindowArgs& args) noexcept {
    auto made = UniquePtr<MeshSectionMenu>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const AssetEditorArgs& editor = *args.editor;
    if (auto started = made.Value()->Start({.document = editor.details.document,
                                            .commands = editor.details.commands,
                                            .mesh = editor.details.object,
                                            .window = editor.window,
                                            .layout = layout_.Get(),
                                            .state = &previewState_,
                                            .viewport = preview_->Viewport().Get(),
                                            .packages = editor.details.assets != nullptr
                                                            ? &editor.details.assets->Packages()
                                                            : nullptr,
                                            .settings = editor.preview.settings});
        !started) {
        return started;
    }

    sectionMenu_ = Move(made.Value());
    preview_->SetSectionMenu(MeshPreview::SectionMenu::CreateLambda(
        [menu = sectionMenu_.Get()](MeshSectionRef section,
                                    const EditorViewportClick& click) noexcept {
            menu->Open(section, click);
        }));
    return Result<void>::Success();
}

Result<void> MeshEditorWindow::StartClothPaint(const MeshEditorWindowArgs& args) noexcept {
    auto made = UniquePtr<ClothPaintViewportTool>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    paintTool_ = Move(made.Value());
    preview_->SetHiddenSections(MeshPreview::HiddenSections::CreateLambda(
        [tool = paintTool_.Get()](uint32 lod, Array<uint32>& out) noexcept {
            return tool->AppendHiddenSections(lod, out);
        }));
    preview_->SetClothStopped(MeshPreview::ClothStopped::CreateLambda(
        [tool = paintTool_.Get()]() noexcept { return tool->StopsCloth(); }));
    return paintTool_->Start({.clothing = clothing_.Get(),
                              .viewport = preview_->Viewport().Get(),
                              .settings = args.editor->preview.settings,
                              .isActive = Delegate<bool()>::CreateLambda(
                                  [this]() noexcept { return IsClothPaintActive(); }),
                              .commandSet = args.commandSet,
                              .bindings = args.editor->bindings});
}

Result<void> MeshEditorWindow::StartSkeletalView(const MeshEditorWindowArgs& args) noexcept {
    const AssetEditorArgs& editor = *args.editor;
    NamePool* const names = editor.details.document->History().Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto made = UniquePtr<SkeletalMeshViewTool>::TryMake(allocator_, allocator_);
    auto source = UniquePtr<PreviewSkeletonReader>::TryMake(allocator_, *preview_, *names);
    if (!made || !source) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    EditorAssetSession* const assets = editor.details.assets;
    if (auto started =
            made.Value()->Start({.document = editor.details.document,
                                 .commands = editor.details.commands,
                                 .mesh = editor.details.object,
                                 .packages = assets != nullptr ? &assets->Packages() : nullptr,
                                 .viewport = preview_->Viewport().Get(),
                                 .shaper = editor.details.shaper,
                                 .state = skeleton_->State(),
                                 .editing = skeleton_->Editing(),
                                 .options = skeleton_->Options(),
                                 .bones = skeleton_->BonePose(),
                                 .source = UniquePtr<SkeletonPoseSource>(Move(source.Value())),
                                 .preview = &previewState_,
                                 .paint = paintTool_.Get(),
                                 .socketCommands = skeleton_->Commands(),
                                 .extensions = &extensions_});
        !started) {
        return started;
    }

    skeletalViewTool_ = Move(made.Value());
    SkeletalMeshViewTool* const tool = skeletalViewTool_.Get();
    preview_->SetElementPick(MeshPreview::ElementPick::CreateLambda(
        [tool](const EditorPreviewPick& pick) noexcept { return tool->OnPick(pick); }));
    preview_->SetElementFocus(
        MeshPreview::ElementFocus::CreateLambda([tool]() noexcept { return tool->Focus(); }));
    return Result<void>::Success();
}

Result<void> MeshEditorWindow::StartExtensions(const MeshEditorWindowArgs& args) noexcept {
    if (args.meshExtensions == nullptr || args.meshExtensions->Entries().IsEmpty()) {
        return Result<void>::Success();
    }

    const AssetEditorArgs& editor = *args.editor;
    auto question = SharedPtr<MeshEditCloseQuestion>::TryMake(
        allocator_, allocator_, extensions_, editor.details.assets, mesh_, editor.details.shaper);
    if (!question) {
        return Result<void>::Failure(question.Error());
    }

    closeQuestion_ = Move(question.Value());
    for (const auto& entry : args.meshExtensions->Entries()) {
        auto host = UniquePtr<MeshEditorWindowHost>::TryMake(
            allocator_, MeshEditorWindowHost::Args{.document = editor.details.document,
                                                   .commands = editor.details.commands,
                                                   .mesh = mesh_,
                                                   .assets = editor.details.assets,
                                                   .docks = docks_.Get(),
                                                   .shaper = editor.details.shaper,
                                                   .window = editor.window,
                                                   .settings = editor.preview.settings,
                                                   .bindings = editor.bindings,
                                                   .shellCommands = editor.preview.commands,
                                                   .lease = entry->lease,
                                                   .preview = preview_.Get(),
                                                   .previewState = &previewState_,
                                                   .skeleton = skeleton_->State(),
                                                   .viewTool = skeletalViewTool_.Get()});
        if (!host) {
            return Result<void>::Failure(host.Error());
        }

        auto made = entry->make.Execute(allocator_, *host.Value());
        Result<void> added = made ? extensions_.Add(entry->handle, entry->lease,
                                                    UniquePtr<MeshEditorHost>(Move(host.Value())),
                                                    Move(made.Value()), docks_.Get())
                                  : Result<void>::Failure(made.Error());
        if (!added) {
            Log::Warning(LogEditorMesh,
                         "The mesh editor extension {Name} could not start; the window opens "
                         "without it ({Error})",
                         entry->name.View(), ErrorCodeName(added.Error()));
        }
    }

    previewState_.SetLodHeld(
        Delegate<bool()>::CreateRaw(&extensions_, &MeshEditorExtensions::IsToolActive));
    preview_->SetSkeletalFrame(
        MeshPreview::SkeletalFrame::CreateLambda([this](double seconds) noexcept {
            extensions_.Tick(seconds);
            if (extensions_.NeedsTick()) {
                preview_->Viewport()->View().RequestRedraw();
            }
        }));
    return Result<void>::Success();
}

void MeshEditorWindow::RemoveExtension(uint64 handle) noexcept {
    if (!released_) {
        extensions_.Remove(handle, docks_.Get());
    }
}

Result<void> MeshEditorWindow::PrepareSave() noexcept {
    return extensions_.BeforeSave();
}

void MeshEditorWindow::FinishSave() noexcept {
    extensions_.AfterSave();
}

Result<void> MeshEditorWindow::StartStaticView(const MeshEditorWindowArgs& args) noexcept {
    auto made = UniquePtr<StaticMeshViewTool>::TryMake(allocator_, allocator_);
    auto source = UniquePtr<PreviewMeshReader>::TryMake(allocator_, *preview_);
    if (!made || !source) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const AssetEditorArgs& editor = *args.editor;
    if (auto started =
            made.Value()->Start({.document = editor.details.document,
                                 .commands = editor.details.commands,
                                 .mesh = editor.details.object,
                                 .viewport = preview_->Viewport().Get(),
                                 .shaper = editor.details.shaper,
                                 .source = UniquePtr<MeshDrawSource>(Move(source.Value())),
                                 .preview = &previewState_,
                                 .sockets = &sockets_->Editing(),
                                 .collision = collision_ ? &collision_->Editing() : nullptr,
                                 .editCommands = sockets_->Commands()});
        !started) {
        return started;
    }

    viewTool_ = Move(made.Value());
    preview_->SetStaticMeshFrame(
        MeshPreview::StaticMeshFrame::CreateRaw(this, &MeshEditorWindow::UpdateMaterialViews));
    // 에셋 세션이 없는 창은 원본을 고치지 못한다(UV 콤보에 지우기 항목이 없다).
    if (editor.details.assets == nullptr) {
        return Result<void>::Success();
    }

    auto removal = SharedPtr<StaticMeshUvRemoval>::TryMake(allocator_, allocator_);
    if (!removal) {
        return Result<void>::Failure(removal.Error());
    }

    StaticMeshUvRemoval::ShownStateHook shownState;
    const AssetDocument* const asset = editor.details.document->AsAssetDocument();
    if (editor.appliedEdits != nullptr && asset != nullptr) {
        shownState = StaticMeshUvRemoval::ShownStateHook::CreateLambda(
            [edits = editor.appliedEdits, id = asset->GetAssetId()]() noexcept {
                return edits->ShownState(id);
            });
    }

    if (auto started = removal.Value()->Start({.document = editor.details.document,
                                               .commands = editor.details.commands,
                                               .mesh = editor.details.object,
                                               .assets = editor.details.assets,
                                               .window = editor.window,
                                               .view = viewTool_.Get(),
                                               .shaper = editor.details.shaper,
                                               .docks = WeakPtr<ui::DockManager>(docks_),
                                               .shownState = Move(shownState)});
        !started) {
        return started;
    }

    uvRemoval_ = Move(removal.Value());
    return Result<void>::Success();
}

void MeshEditorWindow::SetViewCommands(const WeakPtr<MeshEditorWindow>& self,
                                       const SharedPtr<ui::CommandList>& commands) noexcept {
    if ((!viewTool_ && !skeletalViewTool_) || !commands) {
        return;
    }

    preview_->Viewport()->SetShowMenu(
        ui::MenuFill::CreateLambda([self, commands, kind = kind_](ui::MenuBuilder& menu) noexcept {
            const SharedPtr<MeshEditorWindow> window = self.Lock();
            if (!window) {
                return Result<void>::Success();
            }

            if (kind == MeshEditorKind::Skeletal) {
                return FillSkeletalMeshShowMenu(menu, commands, self, window->GetAllocator());
            }

            FillStaticMeshShowMenu(menu, *commands);
            return Result<void>::Success();
        }));
}

Result<void> MeshEditorWindow::RegisterPreviewScene(const MeshEditorWindowArgs& args,
                                                    ui::DockManager& area) noexcept {
    const AssetEditorArgs& editor = *args.editor;
    auto made = SharedPtr<PreviewSceneTab>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const MeshPreview* preview = preview_.Get();
    if (auto started = made.Value()->Start(
            {.viewports = args.viewports,
             .settings = editor.preview.settings,
             .commands = editor.preview.commands,
             .shaper = editor.details.shaper,
             .scene = Delegate<EditorPreviewScene*()>::CreateLambda([preview]() noexcept {
                 return preview != nullptr ? preview->Scene() : nullptr;
             })});
        !started) {
        return started;
    }

    previewScene_ = Move(made.Value());
    return RegisterPreviewSceneTab(allocator_, area, MeshEditorTabsOf(args.kind).previewScene,
                                   previewScene_);
}

Result<void> MeshEditorWindow::RegisterCollision(const MeshEditorWindowArgs& args,
                                                 ui::DockManager& area) noexcept {
    auto made = SharedPtr<MeshCollisionTools>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto started = made.Value()->Start(*args.editor, *args.collisionWorker); !started) {
        return started;
    }

    collision_ = Move(made.Value());
    return RegisterLazyTab(allocator_, area, args.editor->details.shaper,
                           StaticMeshEditorConvexDecompositionTab,
                           StaticMeshEditorConvexDecompositionText,
                           panel_icons::ConvexDecomposition, collision_->Decomposition());
}

Result<void> MeshEditorWindow::RegisterSockets(const MeshEditorWindowArgs& args,
                                               ui::DockManager& area) noexcept {
    auto made = SharedPtr<MeshSocketTools>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto started = made.Value()->Start({.editor = args.editor,
                                            .extensions = args.extensions,
                                            .commands = args.commands,
                                            .collision = collision_});
        !started) {
        return started;
    }

    sockets_ = Move(made.Value());
    return RegisterLazyTab(allocator_, area, args.editor->details.shaper,
                           StaticMeshEditorSocketManagerTab, StaticMeshEditorSocketManagerText,
                           panel_icons::SocketManager, sockets_->Tab());
}

bool MeshEditorWindow::IsClothPaintActive() const noexcept {
    return !released_ && clothing_ && clothing_->Paint().IsActive() &&
           docks_->IsOpenInGroup(SkeletalMeshEditorClothingTab);
}

void MeshEditorWindow::SetClothPaintActive(bool active) noexcept {
    if (released_ || !clothing_) {
        return;
    }

    // 칠하는 동안에는 확장의 도구가 입력을 받지 못한다.
    if (active && !extensions_.BeforeMeshEdit("Cloth Paint")) {
        return;
    }

    if (active) {
        // 닫힌 탭을 열면 내용이 칠하기를 끄므로 탭이 먼저다.
        if (auto shown = docks_->InvokeTab(SkeletalMeshEditorClothingTab); !shown) {
            Log::Warning(LogEditorMesh,
                         "The cloth paint tool needs the Clothing tab, which could not be opened "
                         "({Error})",
                         ErrorCodeName(shown.Error()));
            return;
        }
    }

    clothing_->Paint().SetActive(active);
}

void MeshEditorWindow::FindCurveUses(Name curve) noexcept {
    if (released_ || !nameFind_) {
        return;
    }

    auto shown = docks_->InvokeTab(SkeletalMeshEditorFindReplaceTab);
    if (shown && curve.IsNone()) {
        shown = nameFind_->FindUses({.kind = AnimationNameKind::Curve});
    } else if (shown) {
        const CurveInfoItem* const item = curves_ ? curves_->State()->Find(curve) : nullptr;
        shown = item != nullptr ? nameFind_->FindUses({.kind = AnimationNameKind::Curve,
                                                       .name = item->text.View(),
                                                       .morphTargets = item->info.isMorphTarget,
                                                       .materials = item->info.isMaterial})
                                : Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!shown) {
        Log::Warning(LogEditorMesh, "The uses of a curve could not be found ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

bool MeshEditorWindow::HasUnapplied() const noexcept {
    return (layout_ && layout_->HasUnapplied()) || extensions_.HasUnapplied();
}

Result<void> MeshEditorWindow::AskBeforeClose(AssetEditorCloseReply&& reply) noexcept {
    if (!layout_ || !docks_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!closeQuestion_ || !extensions_.HasUnapplied()) {
        return layout_->AskBeforeClose(*docks_, Move(reply));
    }

    // LOD 설정의 물음이 먼저다. "적용"이면 확장의 것도 이미 적용됐을 수 있고, 그러면 다시 묻지
    // 않는다.
    auto next = AssetEditorCloseReply::TryCreateLambda(
        allocator_, [question = closeQuestion_, docks = docks_,
                     reply = Move(reply)](bool close) mutable noexcept {
            if (!close) {
                reply.Execute(false);
                return;
            }

            // 물음이 열리지 않으면 답이 오지 않으므로 닫지 않는다고 답한다.
            if (auto asked = question->Ask(*docks, Move(reply)); !asked) {
                Log::Warning(LogEditorMesh,
                             "The mesh edits could not be asked about, so the window stays open "
                             "({Error})",
                             ErrorCodeName(asked.Error()));
                reply.ExecuteIfBound(false);
            }
        });
    if (!next) {
        return Result<void>::Failure(next.Error());
    }

    return layout_->AskBeforeClose(*docks_, Move(next.Value()));
}

bool MeshEditorWindow::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    if (!MeshEditorSelfExpect(docks_ && details_.element && viewport_,
                              "the window has its dock area and tab contents", passed)) {
        return false;
    }

    if (context.waitsOnly) {
        return MeshEditorSelfExpect(preview_ && preview_->SelfCheck(context),
                                    "the preview shows its mesh", passed);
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
    // 버려도 되는 프로젝트에 새로 만든 메시는 비어 있다 — 미리보기 그림은 엔진 메시와 임포트한 메시
    // 창이 본다.
    if (preview_ && !context.scratchProject) {
        passed = SelfCheckPreview(context) && passed;
    }

    if (kind_ == MeshEditorKind::Skeletal && !context.scratchProject) {
        MeshEditorSelfExpect(CheckSectionPicking(*this, context),
                             "a click highlights a section of the mesh", passed);
        passed = SelfCheckPreviewScene(context) && passed;
        MeshEditorSelfExpect(document_ != nullptr && assets_ != nullptr &&
                                 CheckClothPaintDrawing({.window = *this,
                                                         .history = document_->History(),
                                                         .packages = assets_->Packages(),
                                                         .mesh = mesh_},
                                                        context),
                             "the cloth paint tool draws over the preview", passed);
        MeshEditorSelfExpect(document_ != nullptr &&
                                 CheckClothMotion(*this, document_->History(), context),
                             "unsaved clothing moves in the preview", passed);
        MeshEditorSelfExpect(extensions_.SelfCheck(context),
                             "the extensions of the window pass their checks", passed);
    }

    if (kind_ == MeshEditorKind::Static && preview_ && !context.scratchProject) {
        MeshEditorSelfExpect(document_ != nullptr && assets_ != nullptr &&
                                 CheckStaticMeshView({.window = *this,
                                                      .history = document_->History(),
                                                      .packages = assets_->Packages(),
                                                      .mesh = mesh_},
                                                     context),
                             "the viewport shows the shapes of the mesh", passed);
    }

    if (kind_ == MeshEditorKind::Skeletal && !context.scratchProject) {
        MeshEditorSelfExpect(CheckSkeletonTree(*this, context), "the skeleton tree shows the bones",
                             passed);
        MeshEditorSelfExpect(CheckSkeletalMeshView(*this, context),
                             "the viewport shows the bones of the mesh", passed);
        MeshEditorSelfExpect(document_ != nullptr &&
                                 CheckSkeletonBonePose(*this, document_->History(), context),
                             "the preview shows the pose of a bone", passed);
        MeshEditorSelfExpect(document_ != nullptr &&
                                 CheckSkeletonSocket(*this, document_->History(), context),
                             "the socket has a gizmo and details", passed);
        MeshEditorSelfExpect(document_ != nullptr &&
                                 CheckSkeletonRetargeting(*this, document_->History(), context),
                             "the skeleton tree shows the retargeting column", passed);
        MeshEditorSelfExpect(document_ != nullptr &&
                                 CheckSkeletonBlendProfiles(*this, document_->History(), context),
                             "the skeleton tree shows a blend profile", passed);
        MeshEditorSelfExpect(document_ != nullptr &&
                                 CheckMeshRelatedAssets(*this, document_->History(), context),
                             "the tool bar shows the related assets", passed);
    }

    // 아래 검사는 기하가 없는 원본 LOD와 본이 없는 천을 메시에 일부러 넣는다. 쿠킹이 이를 거부하는
    // 것이 맞으므로, 로그를 읽는 사람이 결함으로 보지 않게 앞뒤로 알린다.
    if (context.scratchProject) {
        Log::Info(LogEditorMesh, "The self check edits a mesh without geometry; InvalidSource "
                                 "errors of its source preparation are expected from here");
    }

    if (context.scratchProject && kind_ == MeshEditorKind::Static) {
        passed = SelfCheckBuildSettings(context) && passed;
        MeshEditorSelfExpect(collision_ && CheckMeshCollision(*docks_, *collision_, context),
                             "the collision menu and the decomposition tab open", passed);
        MeshEditorSelfExpect(sockets_ && CheckMeshSockets(*docks_, *sockets_, context),
                             "the socket manager edits the mesh", passed);
    } else if (context.scratchProject) {
        // 검사가 만든 메시를 보이는 동안 새로 로드한 메시가 덮지 않게 한다. 로드가 끝나는 때는
        // 프레임과 상관없다.
        holdsMorphMesh_ = true;
        const bool morphsShown = morphs_ && document_ != nullptr && assets_ != nullptr &&
                                 CheckMorphTargets({.docks = *docks_,
                                                    .tools = *morphs_,
                                                    .history = document_->History(),
                                                    .packages = assets_->Packages(),
                                                    .mesh = mesh_},
                                                   context);
        holdsMorphMesh_ = false;
        preview_->RepeatSkinnedLod();
        MeshEditorSelfExpect(morphsShown, "the morph target previewer shows the morph targets",
                             passed);
        passed = SelfCheckSkeletalLods(context) && passed;
        MeshEditorSelfExpect(curves_ && skeleton_ && document_ != nullptr &&
                                 CheckCurveInfos({.docks = *docks_,
                                                  .tools = *curves_,
                                                  .details = *skeleton_->DetailsTab(),
                                                  .history = document_->History()},
                                                 context),
                             "the curve tab and the details show the curves", passed);
        MeshEditorSelfExpect(curves_ && nameFind_ && document_ != nullptr &&
                                 CheckNameFind({.docks = *docks_,
                                                .tab = *nameFind_,
                                                .curves = *curves_,
                                                .history = document_->History()},
                                               context),
                             "the Find/Replace tab finds the curves", passed);
        MeshEditorSelfExpect(clothing_ && document_ != nullptr && assets_ != nullptr &&
                                 CheckClothingTab({.docks = *docks_,
                                                   .tab = *clothing_,
                                                   .history = document_->History(),
                                                   .packages = assets_->Packages(),
                                                   .mesh = mesh_},
                                                  context),
                             "the clothing tab edits the mesh", passed);
        MeshEditorSelfExpect(SelfCheckContentSources() && contentImport_->ReadSources() &&
                                 contentImport_->ReadSources().Value().separate,
                             "the mesh records a separate geometry source", passed);
    }

    if (context.scratchProject) {
        Log::Info(LogEditorMesh, "The self check finished editing the mesh without geometry");
    }

    return passed;
}

bool MeshEditorWindow::SelfCheckPreview(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const bool shows = preview_->SelfCheck(context);
    if (kind_ == MeshEditorKind::Static) {
        const auto* const built = layout_ ? layout_->FindBuiltLod(0) : nullptr;
        MeshEditorSelfExpect(built != nullptr && built->triangles > 0 && built->vertices > 0,
                             "the details know the triangles and vertices of the drawn mesh",
                             passed);
    }

    if (!MeshEditorSelfExpect(shows, "the preview shows the mesh", passed) ||
        !context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return passed;
    }

    {
        ToolBarMenuCheck menu(context, ToolBarMenuCheck::FindCombo::CreateLambda([this]() noexcept {
                                  return FindSelfCheckToolCombo(viewport_.Get(), "LOD Auto");
                              }));
        MeshEditorSelfExpect(menu.Open(), "the preview LOD menu opens", passed);
        MeshEditorSelfExpect(context.capture.Execute(kind_ == MeshEditorKind::Skeletal
                                                         ? SkeletalPreviewLodMenuCaptureName
                                                         : StaticPreviewLodMenuCaptureName),
                             "the preview LOD menu capture is written", passed);
    }

    previewState_.SetLod(0);
    const Optional<int32> shown =
        context.drawFrames.Execute() ? preview_->ShownLod() : Optional<int32>();
    MeshEditorSelfExpect(shown.HasValue() && shown.Value() == 0 &&
                             FindSelfCheckToolCombo(viewport_.Get(), "LOD 0") != nullptr,
                         "the preview tool bar names the chosen LOD", passed);
    previewState_.SetLod(MeshPreviewState::AutoLod);
    MeshEditorSelfExpect(context.drawFrames.Execute() &&
                             FindSelfCheckToolCombo(viewport_.Get(), "LOD Auto") != nullptr,
                         "the preview returns to the automatic LOD", passed);
    return passed;
}

bool MeshEditorWindow::SelfCheckPreviewScene(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const MeshEditorTabs tabs = MeshEditorTabsOf(kind_);
    if (!MeshEditorSelfExpect(previewScene_ && docks_->ActivateTab(tabs.previewScene).IsOk(),
                              "the preview scene settings tab comes forward", passed)) {
        return false;
    }

    const PreviewSceneSettings* settings = previewScene_->Settings();
    MeshEditorSelfExpect(settings != nullptr && settings->HasSettings() &&
                             MeshEditorIsInside(*settings, *docks_),
                         "the preview scene settings can be edited", passed);
    if (context.drawFrames.IsBound() && context.capture.IsBound()) {
        MeshEditorSelfExpect(context.drawFrames.Execute() &&
                                 ShowsSelfCheckText(settings, "Directional Light Intensity"),
                             "the preview scene settings show the profile", passed);
        MeshEditorSelfExpect(context.capture.Execute(PreviewSceneCaptureName),
                             "the preview scene settings capture is written", passed);
    }

    MeshEditorSelfExpect(docks_->ActivateTab(tabs.details).IsOk(),
                         "the details tab comes forward again", passed);
    return passed;
}

bool MeshEditorWindow::SelfCheckContentSources() noexcept {
    if (document_ == nullptr || assets_ == nullptr) {
        return false;
    }

    TransactionHistory& history = document_->History();
    const auto record = [this, &history]() noexcept -> Result<void> {
        auto borrowed = history.Registry().ResolveForWrite<SkeletalMesh>(history.Access(), mesh_);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        MeshLodImportFile& file = value.Value()->contentSources.geometry;
        if (auto root = file.root.TryAssign(ProjectSourceRootName); !root) {
            return root;
        }

        return file.path.TryAssign(GeometrySourceName);
    };
    return EditRecorded(history, assets_->Packages(), "Record Geometry Source",
                        Span<const ObjectHandle>(&mesh_, 1), RecordedWrite::CreateLambda(record))
        .IsOk();
}

bool MeshEditorWindow::SelfCheckLodImport(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    auto* view = ui::ElementCast<InspectorView>(details_.element.Get());
    const uint64 row = view->FindField("StaticMesh/LOD Settings/LODImport").Key();
    if (!MeshEditorSelfExpect(row != 0 && view->Grid() != nullptr && assets_ != nullptr &&
                                  lodImport_ && lodImport_->CanImport(),
                              "the mesh can import LODs", passed)) {
        return false;
    }

    ui::PropertyGrid& grid = *view->Grid();
    // 화면 밖의 행은 요소가 없다. 그 행으로 스크롤한 뒤 강조를 지운다.
    const auto scrollTo = [&grid, &context](uint64 key) noexcept {
        return grid.HighlightItem(key).IsOk() && context.drawFrames.Execute() &&
               grid.HighlightItem(0).IsOk() && context.drawFrames.Execute();
    };
    MeshEditorSelfExpect(scrollTo(row), "the LOD Import row is scrolled into view", passed);
    ui::ComboButton* combo = FindSelfCheckCombo(grid.RowElement(row));
    MeshEditorSelfExpect(combo != nullptr && combo->Open().IsOk() && context.drawFrames.Execute() &&
                             combo->IsOpen(),
                         "the LOD Import menu opens", passed);
    if (context.capture.IsBound()) {
        MeshEditorSelfExpect(context.capture.Execute(LodImportMenuCaptureName),
                             "the LOD Import menu capture is written", passed);
    }

    // 그리는 동안 행이 다시 지어질 수 있어 콤보를 다시 찾는다.
    combo = FindSelfCheckCombo(grid.RowElement(row));
    if (combo != nullptr) {
        combo->Close();
    }

    String path(allocator_);
    if (!MeshEditorSelfExpect(path.TryAssign(assets_->Layout().Root()).IsOk() &&
                                  path.TryAppend(LodImportSourceName).IsOk() &&
                                  WriteSelfCheckFile(path.View(), LodImportSource),
                              "the LOD source file is written", passed)) {
        return false;
    }

    // 창을 숨긴 실행은 OS 대화상자를 열지 않으므로(RocksStrata 33.23절) 파일을 바로 준다.
    MeshEditorSelfExpect(lodImport_->ImportFile(1, path.View()).IsOk() &&
                             context.drawFrames.Execute() && layout_->LodCount() == 2,
                         "LOD 1 is imported", passed);
    if (context.capture.IsBound()) {
        layout_->SelectLod(1);
        MeshEditorSelfExpect(
            context.drawFrames.Execute() &&
                scrollTo(view->FindField("StaticMesh/LOD1/SourceImportFilename").Key()) &&
                context.capture.Execute(LodImportedCaptureName),
            "the imported LOD capture is written", passed);
        const uint64 sections = view->FindField("StaticMesh/LOD1/Sections").Key();
        MeshEditorSelfExpect(
            sections != 0 && grid.SetExpanded(sections, true).IsOk() &&
                context.drawFrames.Execute() &&
                scrollTo(view->FindField("StaticMesh/LOD1/SourceImportFilename").Key()) &&
                context.capture.Execute(LodSectionsCaptureName),
            "the LOD section rows capture is written", passed);
        MeshEditorSelfExpect(sections != 0 && grid.SetExpanded(sections, false).IsOk(),
                             "the LOD section rows are collapsed", passed);
        layout_->SelectLod(0);
        MeshEditorSelfExpect(context.drawFrames.Execute(), "LOD 0 is shown again", passed);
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

    passed = SelfCheckLodImport(context) && passed;
    const uint64 group = view->FindField("StaticMesh/LOD0/BuildSettings").Key();
    MeshEditorSelfExpect(group != 0 && view->Grid() != nullptr &&
                             view->Grid()->SetExpanded(group, true).IsOk() &&
                             context.drawFrames.Execute(),
                         "LOD 0 shows its build settings", passed);
    if (context.capture.IsBound()) {
        MeshEditorSelfExpect(context.capture.Execute(BuildSettingsCaptureName),
                             "the build settings capture is written", passed);
    }

    passed = SelfCheckStagedSettings(context, *view) && passed;
    const MeshBuildSettings* build = layout_->FindBuild(0);
    if (MeshEditorSelfExpect(build != nullptr, "LOD 0 has build settings", passed)) {
        MeshBuildSettings next = *build;
        next.recomputeNormals = !next.recomputeNormals;
        MeshEditorSelfExpect(layout_->StageBuild(0, next) && HasUnapplied(),
                             "a changed build setting waits for Apply Changes", passed);
    }

    return passed;
}

bool MeshEditorWindow::SelfCheckStagedSettings(const PanelSelfCheckContext& context,
                                               InspectorView& view) noexcept {
    bool passed = true;
    if (!MeshEditorSelfExpect(view.Grid() != nullptr && layout_->FindPolyte() != nullptr,
                              "the mesh has Polyte settings", passed)) {
        return false;
    }

    ui::PropertyGrid& grid = *view.Grid();
    const uint64 group = view.FindField("StaticMesh/LOD0/ReductionSettings").Key();
    MeshEditorSelfExpect(
        group != 0 && grid.SetExpanded(group, true).IsOk() && context.drawFrames.Execute() &&
            CaptureField(context, view, "StaticMesh/LOD0/ReductionSettings/ApplyChanges",
                         ReductionSettingsCaptureName),
        "LOD 0 shows its reduction settings", passed);

    const VirtualGeometrySettings stored = *layout_->FindPolyte();
    VirtualGeometrySettings next = stored;
    next.enabled = true;
    next.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
    // 위로 스크롤하면 그 행이 맨 위에 온다. 첫 행이어야 범주 전체가 보인다.
    MeshEditorSelfExpect(layout_->StagePolyte(next) && context.drawFrames.Execute() &&
                             CaptureField(context, view, "StaticMesh/Polyte Settings/enabled",
                                          PolyteSettingsCaptureName),
                         "the Polyte settings are shown", passed);
    MeshEditorSelfExpect(layout_->StagePolyte(stored) && !layout_->IsPolyteStaged() &&
                             context.drawFrames.Execute(),
                         "the Polyte settings return to the stored values", passed);
    return passed;
}

bool MeshEditorWindow::SelfCheckSkeletalLods(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    auto* view = ui::ElementCast<InspectorView>(details_.element.Get());
    if (!MeshEditorSelfExpect(document_ != nullptr && layout_ && view != nullptr &&
                                  context.drawFrames.IsBound() &&
                                  docks_->ActivateTab(MeshEditorTabsOf(kind_).details).IsOk(),
                              "the LOD check has the details view", passed)) {
        return false;
    }

    // 새 메시는 비어 있다. LOD 1까지 빈 원본을 더하고 끝나면 되돌린다.
    TransactionHistory& history = document_->History();
    const usize records = history.UndoCount();
    bool added = true;
    for (uint32 lod = layout_->LodCount(); added && lod < 2; ++lod) {
        added = layout_->AddSourceLod() && context.drawFrames.Execute();
    }

    if (!MeshEditorSelfExpect(added && layout_->LodCount() > 1,
                              "the skeletal mesh details show the LODs", passed)) {
        return false;
    }

    layout_->SelectLod(1);
    const uint64 group = context.drawFrames.Execute()
                             ? view->FindField("SkeletalMesh/LOD1/ReductionSettings").Key()
                             : 0;
    MeshEditorSelfExpect(group != 0 && view->Grid() != nullptr &&
                             view->Grid()->SetExpanded(group, true).IsOk() &&
                             context.drawFrames.Execute() &&
                             CaptureField(context, *view, "SkeletalMesh/LOD1/LODButtons",
                                          SkeletalReductionCaptureName),
                         "LOD 1 shows its reduction settings and its buttons", passed);
    const SkeletalMeshReductionSettings* now = layout_->FindSkeletalReduction(1);
    if (MeshEditorSelfExpect(now != nullptr, "LOD 1 has reduction settings", passed)) {
        const SkeletalMeshReductionSettings stored = *now;
        SkeletalMeshReductionSettings next = stored;
        next.lockEdges = !next.lockEdges;
        MeshEditorSelfExpect(layout_->StageSkeletalReduction(1, next) && HasUnapplied(),
                             "a changed reduction setting waits for Apply Changes", passed);
        MeshEditorSelfExpect(layout_->StageSkeletalReduction(1, stored) && !HasUnapplied(),
                             "the reduction settings return to the stored values", passed);
    }

    layout_->SelectLod(MeshDetailsLayout::AutoLod);
    bool undone = true;
    while (undone && history.UndoCount() > records) {
        undone = history.Undo().IsOk();
    }

    MeshEditorSelfExpect(undone && context.drawFrames.Execute(), "the added LODs are undone",
                         passed);
    return passed;
}

void MeshEditorWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    // 확장은 창의 모든 부품을 빌린다.
    if (preview_) {
        preview_->SetSkeletalFrame({});
    }

    if (const SharedPtr<MeshEditCloseQuestion> question = Move(closeQuestion_)) {
        question->Release();
    }

    extensions_.Release();
    previewState_.SetLodHeld({});
    if (const SharedPtr<RelatedAssetBar> related = Move(relatedAssets_)) {
        related->Release();
    }

    // 도구는 천 상태와 viewport를 빌린다.
    const UniquePtr<ClothPaintViewportTool> paintTool = Move(paintTool_);
    if (paintTool) {
        preview_->SetHiddenSections({});
        preview_->SetClothStopped({});
        paintTool->Release();
    }

    // 스킨 메시의 보기 도구는 칠하기 도구를 품고 스켈레톤 도구와 미리보기를 빌린다.
    if (const UniquePtr<SkeletalMeshViewTool> viewTool = Move(skeletalViewTool_)) {
        preview_->SetElementPick({});
        preview_->SetElementFocus({});
        preview_->Viewport()->SetShowMenu({});
        viewTool->Release();
    }

    if (const UniquePtr<MeshSectionMenu> sectionMenu = Move(sectionMenu_)) {
        preview_->SetSectionMenu({});
        sectionMenu->Release();
    }

    if (const UniquePtr<MeshSkeletonTools> skeleton = Move(skeleton_)) {
        preview_->SetSkinnedLodShown({});
        preview_->SetBonePose({});
        preview_->SetSkeletalPoseShown({});
        skeleton->Release();
    }

    if (const SharedPtr<NameFindTab> nameFind = Move(nameFind_)) {
        nameFind->Release();
    }

    if (const UniquePtr<MeshCurveTools> curves = Move(curves_)) {
        curves->Release();
    }

    if (const UniquePtr<MeshMorphTools> morphs = Move(morphs_)) {
        preview_->SetMorphWeights({});
        morphs->Release();
    }

    // UV 지우기는 보기 도구를 빌린다.
    if (const SharedPtr<StaticMeshUvRemoval> removal = Move(uvRemoval_)) {
        removal->Release();
    }

    // 보기 도구는 소켓과 충돌의 고른 것, 미리보기를 빌린다.
    if (const UniquePtr<StaticMeshViewTool> viewTool = Move(viewTool_)) {
        preview_->SetStaticMeshFrame({});
        preview_->Viewport()->SetShowMenu({});
        viewTool->Release();
    }

    // 소켓 도구는 충돌 도구를 빌린다.
    if (const SharedPtr<MeshSocketTools> sockets = Move(sockets_)) {
        sockets->Release();
    }

    // 도는 나누기와 열린 물음은 문서보다 먼저 끝낸다.
    if (const SharedPtr<MeshCollisionTools> collision = Move(collision_)) {
        collision->Release();
    }

    // 탭 내용은 미리보기 장면을 가리킨다.
    if (const SharedPtr<PreviewSceneTab> previewScene = Move(previewScene_)) {
        previewScene->Release();
    }

    if (preview_) {
        preview_->Release();
        preview_->SetStaticMeshShown({});
        preview_->SetSectionBounds({});
    }

    if (sectionBounds_) {
        sectionBounds_->Release();
    }

    if (const SharedPtr<ClothingTab> clothing = Move(clothing_)) {
        clothing->Release();
    }

    if (details_.release.IsBound()) {
        Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    // 세부 내용이 먼저, 상태 객체가 뒤다(29장 ST6d4 "인스턴스 배치").
    if (const SharedPtr<MeshDetailsLayout> layout = Move(layout_)) {
        layout->Release();
    }

    if (const SharedPtr<MeshLodImport> lodImport = Move(lodImport_)) {
        lodImport->Release();
    }

    if (const SharedPtr<SkeletalContentImport> contentImport = Move(contentImport_)) {
        contentImport->Release();
    }

    assets_ = nullptr;
    document_ = nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
