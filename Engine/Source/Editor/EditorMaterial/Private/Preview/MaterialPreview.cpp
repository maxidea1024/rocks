#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPreview.h"

#include "../Apply/MaterialApplyFlow.h"
#include "../EditorMaterialLog.h"
#include "../Functions/MaterialSubject.h"
#include "MaterialEditorPreferences.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Localization/Loc.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>

// 머티리얼 편집기의 미리보기다(Docs/Design/MaterialEditor 6장).
namespace rocks::editor {

namespace {

constexpr StringView MaterialPreviewWorldName = "MaterialPreview";
constexpr TextLiteral MaterialPreviewDomainText =
    Loc("MaterialEditor.Preview.DomainNotSupported",
        "The preview supports Surface and User Interface materials only.");
constexpr TextLiteral MaterialPreviewNoParentText =
    Loc("MaterialEditor.Preview.NoParent", "This instance has no parent.");
constexpr TextLiteral MaterialPreviewMissingParentText =
    Loc("MaterialEditor.Preview.MissingParent",
        "The parent material could not be read. See the Output Log for details.");
constexpr TextLiteral MaterialPreviewFunctionNoFileText =
    Loc("MaterialEditor.Preview.FunctionNoFile", "Save this material function to preview it.");
constexpr TextLiteral MaterialPreviewFunctionReferenceText =
    Loc("MaterialEditor.Preview.FunctionMissingReference",
        "This material function cannot be previewed because it uses a missing asset.");
constexpr TextLiteral MaterialPreviewFunctionReadOnlyText =
    Loc("MaterialEditor.Preview.FunctionReadOnly",
        "This material function cannot be previewed because it is read-only.");
constexpr TextLiteral MaterialPreviewFunctionText =
    Loc("MaterialEditor.Preview.FunctionFailed",
        "This material function cannot be previewed. See the Output Log for details.");
constexpr TextLiteral MaterialPreviewMaterialText =
    Loc("MaterialEditor.Preview.MaterialFailed",
        "The material could not be shown. See the Output Log for details.");
constexpr TextLiteral MaterialPreviewMeshText =
    Loc("MaterialEditor.Preview.MeshFailed",
        "The preview mesh could not be shown. See the Output Log for details.");
constexpr TextLiteral MaterialPreviewTextureText =
    Loc("MaterialEditor.Preview.TextureFailed",
        "A texture of the material could not be shown. See the Output Log for details.");
constexpr TextLiteral MaterialPreviewCollectionText =
    Loc("MaterialEditor.Preview.ParameterCollection",
        "A parameter collection of the material is missing or has changed since the material "
        "was cooked.");
constexpr TextLiteral MaterialPreviewTextureKindText = Loc(
    "MaterialEditor.Preview.TextureKind", "User Interface materials can only read 2D textures.");
constexpr TextLiteral MaterialPreviewOldText =
    Loc("MaterialEditor.Preview.OldVersion",
        "The latest changes could not be shown. See the Output Log for details.");
constexpr TextLiteral MaterialPreviewLiveOffText =
    Loc("MaterialEditor.Preview.LiveUpdateOff", "Live Update is off.");
constexpr TextLiteral MaterialPreviewNoFileText =
    Loc("MaterialEditor.Preview.SavedNoFile",
        "The preview shows the saved version. Save this asset to see its changes.");
constexpr TextLiteral MaterialPreviewReadOnlyText =
    Loc("MaterialEditor.Preview.SavedReadOnly",
        "The preview shows the saved version because this asset is read-only.");
constexpr TextLiteral MaterialPreviewMissingReferenceText =
    Loc("MaterialEditor.Preview.SavedMissingReference",
        "The preview shows the saved version because this asset uses a missing asset.");
constexpr TextLiteral MaterialPreviewShadersText =
    Loc("MaterialEditor.Preview.Shaders", "Shaders: {Count}",
        {.note = "The number of compiled shaders of the material, shown over the preview."});
// 메시가 보인 뒤 렌더 캐시가 머티리얼을 받을 때까지 두는 프레임 수다(장면 연결은 다음 프레임에
// 요청한다). 그래도 없으면 요청이 실패한 것이다.
constexpr uint32 MaterialRequestFrames = 3;
// 처음 카메라 방향(도)이다(UE SMaterialEditorViewport.cpp MakeEditorViewportClient).
constexpr double MaterialPreviewPitch = -15.0;
constexpr double MaterialPreviewYaw = -90.0;
// 가까운 평면(cm)이다(UE SMaterialEditor3DPreviewViewport의 OverrideNearClipPlane).
constexpr double MaterialPreviewNearPlane = 1.0;
// Plane은 바닥에 누운 메시다. 앞면이 처음 카메라 쪽(+Y)을 보고 텍스처 위가 화면 위로 가게
// 세운다.
constexpr Rotator<double> MaterialPreviewPlaneRotation(0.0, 0.0, 90.0);

Text ProblemText(MaterialPreviewProblem problem) noexcept {
    switch (problem) {
    case MaterialPreviewProblem::NoParent:
        return Text(MaterialPreviewNoParentText);
    case MaterialPreviewProblem::MissingParent:
        return Text(MaterialPreviewMissingParentText);
    case MaterialPreviewProblem::Domain:
        return Text(MaterialPreviewDomainText);
    case MaterialPreviewProblem::FunctionNoFile:
        return Text(MaterialPreviewFunctionNoFileText);
    case MaterialPreviewProblem::FunctionMissingReference:
        return Text(MaterialPreviewFunctionReferenceText);
    case MaterialPreviewProblem::FunctionReadOnly:
        return Text(MaterialPreviewFunctionReadOnlyText);
    case MaterialPreviewProblem::FunctionFailed:
        return Text(MaterialPreviewFunctionText);
    case MaterialPreviewProblem::Mesh:
        return Text(MaterialPreviewMeshText);
    case MaterialPreviewProblem::Material:
        return Text(MaterialPreviewMaterialText);
    case MaterialPreviewProblem::Texture:
        return Text(MaterialPreviewTextureText);
    case MaterialPreviewProblem::ParameterCollection:
        return Text(MaterialPreviewCollectionText);
    case MaterialPreviewProblem::TextureKind:
        return Text(MaterialPreviewTextureKindText);
    case MaterialPreviewProblem::None:
        break;
    }

    return Text();
}

Text NoticeText(MaterialPreviewNotice notice) noexcept {
    switch (notice) {
    case MaterialPreviewNotice::OldVersion:
        return Text(MaterialPreviewOldText);
    case MaterialPreviewNotice::LiveUpdateOff:
        return Text(MaterialPreviewLiveOffText);
    case MaterialPreviewNotice::SavedNoFile:
        return Text(MaterialPreviewNoFileText);
    case MaterialPreviewNotice::SavedReadOnly:
        return Text(MaterialPreviewReadOnlyText);
    case MaterialPreviewNotice::SavedMissingReference:
        return Text(MaterialPreviewMissingReferenceText);
    case MaterialPreviewNotice::None:
        break;
    }

    return Text();
}

MaterialPreviewProblem ProblemOf(MaterialFlatProblem problem) noexcept {
    switch (problem) {
    case MaterialFlatProblem::Material:
        return MaterialPreviewProblem::Material;
    case MaterialFlatProblem::Texture:
        return MaterialPreviewProblem::Texture;
    case MaterialFlatProblem::ParameterCollection:
        return MaterialPreviewProblem::ParameterCollection;
    case MaterialFlatProblem::TextureKind:
        return MaterialPreviewProblem::TextureKind;
    case MaterialFlatProblem::None:
        break;
    }

    return MaterialPreviewProblem::None;
}

uint64 SlotBit(usize slot) noexcept {
    return slot < ComponentMaterialSlotCount ? uint64{1} << slot : 0;
}

bool IsPreviewMeshType(TypeId type) noexcept {
    return type == ObjectTypeIdOf<StaticMesh>() || type == ObjectTypeIdOf<SkeletalMesh>();
}

} // namespace

MaterialPreview::MaterialPreview(Allocator& allocator) noexcept
    : allocator_(allocator), mesh_(allocator) {
}

MaterialPreview::~MaterialPreview() noexcept {
    Release();
}

Result<void> MaterialPreview::Build(const AssetEditorArgs& editor,
                                    MaterialEditorPreferences& preferences,
                                    MaterialPreviewArgs&& args) noexcept {
    const AssetDocument* document =
        editor.details.document != nullptr ? editor.details.document->AsAssetDocument() : nullptr;
    if (document == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    document_ = document;
    material_ = editor.details.object;
    applying_ = args.applying;
    assets_ = editor.details.assets;
    browsing_ = editor.details.browsing;
    scenes_ = editor.preview.scenes;
    preferences_ = &preferences;
    thumbnails_ = editor.details.thumbnails;
    shaper_ = editor.details.shaper;
    slots_ = preferences.Values().previewSlots;
    seenRevision_ = document->Revision();
    hasGivenValues_ = args.values.HasValue();
    if (hasGivenValues_) {
        edited_ = *args.values;
    } else {
        auto edited = ReadEdited();
        if (!edited) {
            return Result<void>::Failure(edited.Error());
        }

        edited_ = edited.Value();
    }

    shownAsset_ = AssetToShow();
    shownDomain_ = edited_.domain;
    choice_ = InitialMaterialPreviewChoice(edited_.mesh, preferences.Values());
    auto viewport = SharedPtr<EditorPreviewViewport>::TryMake(
        allocator_, allocator_, editor.details.shaper,
        EditorPreviewViewportArgs{.scenes = editor.preview.scenes,
                                  .commands = editor.preview.commands,
                                  .menus = editor.preview.menus,
                                  .initialPitch = MaterialPreviewPitch,
                                  .initialYaw = MaterialPreviewYaw,
                                  .nearPlane = MaterialPreviewNearPlane,
                                  .profiles = args.viewports});
    if (!viewport) {
        return Result<void>::Failure(viewport.Error());
    }

    if (auto ready = viewport.Value()->Initialize(); !ready) {
        return ready;
    }

    viewport_ = Move(viewport.Value());
    if (editor.preview.worlds == nullptr || !editor.preview.worlds->IsReady()) {
        // 셸 렌더가 없다(시험·장면 연결 실패 — 셸이 이미 까닭을 남겼다). viewport가 안내 글을
        // 보인다.
        return Result<void>::Success();
    }

    Result<void> built = BuildScene(editor);
    if (built) {
        built = editor.preview.worlds->AddFrameClient(*this);
    }

    if (!built) {
        Log::Error(LogEditorMaterial, "The material preview scene could not be built ({Error})",
                   ErrorCodeName(built.Error()));
        mesh_.Forget();
        scene_.Reset();
        viewport_->SetProblem(Text(MaterialPreviewMaterialText));
        return Result<void>::Success();
    }

    host_ = editor.preview.worlds;
    materials_ = args.flat.materials;
    if (args.flat.CanDraw()) {
        auto made = MaterialFlatPreview::Create(allocator_, shaper_, preferences, Move(args.flat));
        const Result<void> placed =
            made ? viewport_->SetReplacement(made.Value()->View(), made.Value()->ToolBar().Root())
                 : Result<void>::Failure(made.Error());
        if (placed) {
            flat_ = Move(made.Value());
        } else {
            Log::Error(LogEditorMaterial,
                       "The preview of User Interface materials could not be built ({Error})",
                       ErrorCodeName(placed.Error()));
        }
    }

    MaterialPreview* self = this;
    viewport_->SetTargetBounds(EditorPreviewViewport::TargetBounds::CreateLambda(
        [self]() noexcept { return self->TargetBounds(); }));
    viewport_->SetAssetDrop(
        {.accepts = Delegate<bool(const AssetDragItem&)>::CreateLambda(
             [](const AssetDragItem& item) noexcept { return IsPreviewMeshType(item.type); }),
         .drop = Delegate<void(const AssetDragItem&)>::CreateLambda(
             [self](const AssetDragItem& item) noexcept {
                 self->Choose({.shape = MaterialPreviewShape::Mesh, .mesh = item.asset});
             })});
    viewport_->SetScene(scene_.Get());
    UpdateScreen();
    Show(choice_);
    return Result<void>::Success();
}

Result<void> MaterialPreview::BuildScene(const AssetEditorArgs& editor) noexcept {
    auto scene =
        EditorPreviewScene::Create(allocator_, *editor.preview.worlds, MaterialPreviewWorldName,
                                   AssetPreviewProfile(allocator_));
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    scene_ = Move(scene.Value());
    if (editor.preview.settings != nullptr) {
        if (auto followed = scene_->FollowSettings(*editor.preview.settings); !followed) {
            return followed;
        }
    }

    return mesh_.Show(scene_->GetWorld(), EditorPreviewMeshKind::Static, {});
}

void MaterialPreview::Release() noexcept {
    if (host_ != nullptr) {
        host_->RemoveFrameClient(*this);
        host_ = nullptr;
    }

    if (viewport_) {
        // view 토큰을 World보다 먼저 놓는다.
        viewport_->SetScene(nullptr);
        viewport_->SetTargetBounds({});
        viewport_->SetAssetDrop({});
        (void)viewport_->SetReplacement({}, {});
    }

    if (flat_) {
        flat_->Release();
        flat_.Reset();
    }

    materials_.Reset();
    mesh_.Forget();
    scene_.Reset();
    document_ = nullptr;
    assets_ = nullptr;
    browsing_ = nullptr;
    thumbnails_ = nullptr;
    scenes_ = nullptr;
    preferences_ = nullptr;
    applying_ = nullptr;
}

Result<MaterialPreviewValues> MaterialPreview::ReadEdited() const noexcept {
    const TransactionHistory& history = document_->History();
    const auto subject = MaterialSubject::Read(history.Registry(), history.Access(), material_);
    if (!subject) {
        return Result<MaterialPreviewValues>::Failure(subject.Error());
    }

    const MaterialSubject& read = subject.Value();
    return Result<MaterialPreviewValues>::Success(
        {.mesh = read.PreviewMesh(),
         .domain = read.Traits().domain,
         .hasStaticMeshInput = read.HasStaticMeshInput(*history.Registry().Names())});
}

MaterialPreviewProblem MaterialPreview::FunctionProblem() const noexcept {
    switch (applying_->WhyNoPreview()) {
    case UnshownEditsReason::NoFile:
        return MaterialPreviewProblem::FunctionNoFile;
    case UnshownEditsReason::MissingReference:
        return MaterialPreviewProblem::FunctionMissingReference;
    case UnshownEditsReason::ReadOnly:
        return MaterialPreviewProblem::FunctionReadOnly;
    case UnshownEditsReason::None:
        break;
    }

    return MaterialPreviewProblem::FunctionFailed;
}

AssetId MaterialPreview::AssetToShow() const noexcept {
    if (applying_ != nullptr) {
        return applying_->ShownAsset();
    }

    return edited_.problem == MaterialPreviewProblem::None ? document_->GetAssetId() : AssetId{};
}

bool MaterialPreview::IsDomainShown() const noexcept {
    return viewedNode_ == Guid{} ? shownDomain_ == MaterialDomain::Surface
                                 : shownDomain_ != MaterialDomain::PostProcess;
}

bool MaterialPreview::IsMeshShown() const noexcept {
    return !isFlat_ && IsDomainShown();
}

void MaterialPreview::UpdateScreen() noexcept {
    const MaterialFlatReading version =
        materials_ ? materials_->Read(shownAsset_) : MaterialFlatReading{};
    const bool isKnown = version.state == MaterialFlatState::Ready;
    // 편집한 값이 화면에 갈 길이 없으면 화면에 있는 판을 따른다.
    const bool followsEdits = applying_ == nullptr ||
                              (applying_->IsLive() && (!applying_->HasUnapplied() ||
                                                       !(shownAsset_ == document_->GetAssetId())));
    if (followsEdits) {
        shownDomain_ = edited_.domain;
    } else if (isKnown) {
        shownDomain_ = version.domain;
    }

    const bool isFlat = shownDomain_ == MaterialDomain::UserInterface;
    isDomainPending_ = isKnown && !version.isRefreshFailed &&
                       (version.domain == MaterialDomain::UserInterface) != isFlat;
    if (isFlat != isFlat_) {
        isFlat_ = isFlat;
        viewport_->ShowReplacement(isFlat);
    }

    if (IsMeshShown() != isMeshPlaced_) {
        PlaceMeshOrWarn();
    }
}

void MaterialPreview::Update() noexcept {
    if (!flat_) {
        return;
    }

    flat_->Show(FlatAsset());
    if (isFlat_) {
        flat_->Update(flatSeconds_);
    }

    flatSeconds_ = 0.0;
}

bool MaterialPreview::NeedsFrames() const noexcept {
    return flat_ &&
           (!(flat_->Image()->Asset() == FlatAsset()) || (isFlat_ && flat_->NeedsFrames()));
}

void MaterialPreview::SetViewedNode(Guid node, const Text& banner) noexcept {
    if (document_ == nullptr) {
        return;
    }

    viewport_->SetBanner(banner.Clone());
    if (node == viewedNode_) {
        return;
    }

    viewedNode_ = node;
    isSwitchingNode_ = applying_ != nullptr;
    if (scene_) {
        UpdateScreen();
        UpdateProblem();
    }
}

void MaterialPreview::Choose(const MaterialPreviewChoice& choice) noexcept {
    if (preferences_ == nullptr) {
        return;
    }

    // 저장하지 못한 까닭은 preferences가 남긴다 — 이 창의 도형은 바꾼다.
    (void)preferences_->SetPreview(choice);
    Show(choice);
}

bool MaterialPreview::IsSlotShown(usize slot) const noexcept {
    return (slots_ & SlotBit(slot)) != 0;
}

void MaterialPreview::ShowSlot(usize slot, bool isShown) noexcept {
    ChangeSlots(SlotBit(slot), isShown ? SlotBit(slot) : 0);
}

void MaterialPreview::ShowAllSlots(bool isShown) noexcept {
    uint64 all = 0;
    for (usize slot = 0; slot < SlotCount(); ++slot) {
        all |= SlotBit(slot);
    }

    ChangeSlots(all, isShown ? all : 0);
}

usize MaterialPreview::SlotCount() const noexcept {
    return mesh_.Read().slots;
}

Result<void> MaterialPreview::ReadSlots(Array<MaterialPreviewSlot>& out) const noexcept {
    return scene_ ? ReadMaterialPreviewSlots(scene_->GetWorld(), mesh_.Component(), out)
                  : Result<void>::Failure(ErrorCode::NotReady);
}

void MaterialPreview::ChangeSlots(uint64 changed, uint64 slots) noexcept {
    const uint64 mine = (slots_ & ~changed) | slots;
    if (preferences_ == nullptr || mine == slots_) {
        return;
    }

    slots_ = mine;
    // 바꾼 슬롯만 저장한다(다른 창이 저장한 나머지 슬롯을 지우지 않는다). 저장하지 못한 까닭은
    // preferences가 남긴다.
    (void)preferences_->SetPreviewSlots((preferences_->Values().previewSlots & ~changed) | slots);
    if (!scene_) {
        return;
    }

    unknownFrames_ = 0;
    if (auto set = SetSlots(0, filledSlots_); !set) {
        Log::Error(LogEditorMaterial, "The preview mesh slots could not be changed ({Error})",
                   ErrorCodeName(set.Error()));
    }

    UpdateProblem();
}

bool MaterialPreview::ShowsMaterial(usize slots) const noexcept {
    for (usize slot = 0; slot < slots; ++slot) {
        if (IsSlotShown(slot)) {
            return true;
        }
    }

    return false;
}

void MaterialPreview::SetShaderCount(uint32 count) noexcept {
    if (viewport_) {
        viewport_->SetCornerText(count != 0 ? Text::Format(Text(MaterialPreviewShadersText),
                                                           {{"Count", static_cast<uint64>(count)}})
                                            : Text());
    }
}

AssetId MaterialPreview::MeshOf(const MaterialPreviewChoice& choice) const noexcept {
    if (choice.shape == MaterialPreviewShape::Mesh) {
        return choice.mesh;
    }

    if (assets_ == nullptr) {
        return {};
    }

    const StringView path = MaterialPreviewShapeInfoOf(choice.shape).path;
    auto logical = ParseLogicalPath(allocator_, path);
    if (!logical) {
        return {};
    }

    auto entry = assets_->Service().Index().FindByPath(logical.Value());
    return entry ? entry.Value()->id : AssetId{};
}

EditorPreviewMeshKind MaterialPreview::KindOf(AssetId mesh) const noexcept {
    // 색인에 없는 메시는 정적 메시로 다룬다(로드가 실패한 까닭을 보인다).
    if (assets_ != nullptr && !mesh.IsNull()) {
        auto entry = assets_->Service().Index().FindById(mesh);
        if (entry && entry.Value()->type == ObjectTypeIdOf<SkeletalMesh>()) {
            return EditorPreviewMeshKind::Skeletal;
        }
    }

    return EditorPreviewMeshKind::Static;
}

void MaterialPreview::Show(const MaterialPreviewChoice& choice) noexcept {
    choice_ = choice;
    if (viewport_) {
        // 콤보 아이콘이 지금 도형이다.
        viewport_->RefreshToolBar();
    }

    if (!scene_) {
        return;
    }

    const AssetId mesh = MeshOf(choice);
    const EditorPreviewMeshKind kind = KindOf(mesh);
    shownKind_ = kind;
    meshMissing_ = mesh.IsNull();
    meshUpdateFailed_ = false;
    filledSlots_ = 1;
    ShareMesh(mesh);
    Result<void> shown = mesh_.Show(scene_->GetWorld(), kind, mesh);
    if (shown) {
        // 종류가 바뀌면 새 컴포넌트다.
        shown = PlaceMesh();
    }

    if (shown) {
        shown = SetSlots(0, 1);
    }

    if (shown) {
        shown = PlacePrimitiveData();
    }

    if (!shown || meshMissing_) {
        meshMissing_ = true;
        Log::Error(LogEditorMaterial, "The preview mesh {Mesh} could not be shown ({Error})",
                   MaterialPreviewShapeInfoOf(choice.shape).label.Source(),
                   ErrorCodeName(shown ? ErrorCode::NotFound : shown.Error()));
    }

    viewport_->RequestFrame();
    UpdateProblem();
}

void MaterialPreview::ShareMesh(AssetId mesh) noexcept {
    if (applying_ == nullptr) {
        return;
    }

    // 선언한 입력으로 그려지면 넘기지 않는다. 그래야 사본과 원본의 쿠킹 키가 같다.
    const bool isDeclared =
        shownKind_ == EditorPreviewMeshKind::Static && edited_.hasStaticMeshInput;
    const AssetId shownOn = isDeclared ? AssetId{} : mesh;
    isAdapting_ = !shownOn.IsNull() && (isAdapting_ || !(shownOn == shownOn_));
    shownOn_ = shownOn;
    applying_->SetShownOn(shownOn);
}

Result<void> MaterialPreview::PlaceMesh() noexcept {
    const Quatd rotation = choice_.shape == MaterialPreviewShape::Plane
                               ? MaterialPreviewPlaneRotation.ToQuaternion()
                               : Quatd::Identity();
    const bool isVisible = IsMeshShown();
    isMeshPlaced_ = isVisible;
    return scene_->GetWorld().With<rocks::MeshComponent>(
        mesh_.Component(), [&rotation, isVisible](rocks::MeshComponent& value) noexcept {
            value.SetVisibility(isVisible);
            return value.SetRelativeRotation(rotation);
        });
}

void MaterialPreview::PlaceMeshOrWarn() noexcept {
    if (auto set = PlaceMesh(); !set) {
        Log::Warning(LogEditorMaterial, "The preview mesh could not be {State} ({Error})",
                     isMeshPlaced_ ? StringView("shown") : StringView("hidden"),
                     ErrorCodeName(set.Error()));
    }
}

void MaterialPreview::SetCustomPrimitiveData(Span<const float> values) noexcept {
    primitiveDataCount_ = values.Left(material::MaxCustomPrimitiveDataFloats).Size();
    for (usize index = 0; index < primitiveDataCount_; ++index) {
        primitiveData_[index] = values[index];
    }

    if (!scene_) {
        return;
    }

    if (auto placed = PlacePrimitiveData(); !placed) {
        Log::Warning(LogEditorMaterial,
                     "The custom primitive data of the preview mesh could not be set ({Error})",
                     ErrorCodeName(placed.Error()));
    }

    viewport_->RequestFrame();
}

Result<void> MaterialPreview::PlacePrimitiveData() noexcept {
    return scene_->GetWorld().With<rocks::MeshComponent>(
        mesh_.Component(), [this](rocks::MeshComponent& value) noexcept {
            // 에셋을 고치지 않는 실행 중 값이다. 앞에서 넣은 더 긴 값을 남기지 않는다.
            value.ResetCustomPrimitiveData();
            return value.SetCustomPrimitiveData(
                0, Span<const float>(primitiveData_, primitiveDataCount_));
        });
}

Result<void> MaterialPreview::SetSlots(usize first, usize count) noexcept {
    // 보일 에셋이 없으면(부모 없는 인스턴스) 모든 슬롯이 빈 참조다.
    SoftObjectRef<MaterialBase> edited(allocator_);
    if (!shownAsset_.IsNull()) {
        if (auto assigned = edited.TryAssign(shownAsset_, {}); !assigned) {
            return assigned;
        }
    }

    // 빈 참조면 메시의 원래 머티리얼이 보인다.
    const SoftObjectRef<MaterialBase> original(allocator_);
    return scene_->GetWorld().With<rocks::MeshComponent>(
        mesh_.Component(), [&](rocks::MeshComponent& value) noexcept {
            for (usize slot = first; slot < count; ++slot) {
                if (auto set = value.SetMaterial(static_cast<int32>(slot),
                                                 IsSlotShown(slot) ? edited : original);
                    !set) {
                    return set;
                }
            }

            return Result<void>::Success();
        });
}

void MaterialPreview::UpdateFrame(double seconds) noexcept {
    ReadDocument();
    UpdateKind();
    UpdateAsset();
    UpdateScreen();
    flatSeconds_ += isFlat_ ? seconds : 0.0;
    const Result<void> updated = mesh_.Update(0);
    if (!updated && !meshUpdateFailed_) {
        Log::Warning(LogEditorMaterial, "The preview mesh could not be updated ({Error})",
                     ErrorCodeName(updated.Error()));
    }

    meshUpdateFailed_ = !updated;
    UpdateSlots();
    UpdateProblem();
}

void MaterialPreview::ReadDocument() noexcept {
    if (hasGivenValues_ || document_->Revision() == seenRevision_) {
        return;
    }

    seenRevision_ = document_->Revision();
    auto edited = ReadEdited();
    if (!edited) {
        Log::Warning(LogEditorMaterial,
                     "The material preview could not read the material ({Error})",
                     ErrorCodeName(edited.Error()));
        return;
    }

    TakeValues(edited.Value());
}

void MaterialPreview::SetValues(const MaterialPreviewValues& values) noexcept {
    // 화면은 다음 UpdateFrame이 맞춘다.
    if (hasGivenValues_ && document_ != nullptr && !(values == edited_)) {
        TakeValues(values);
    }
}

void MaterialPreview::TakeValues(const MaterialPreviewValues& values) noexcept {
    const bool isMeshChanged = !(values.mesh == edited_.mesh);
    const bool isInputChanged = values.hasStaticMeshInput != edited_.hasStaticMeshInput;
    edited_ = values;
    if (isMeshChanged) {
        Show(InitialMaterialPreviewChoice(edited_.mesh, preferences_->Values()));
    } else if (isInputChanged) {
        ShareMesh(MeshOf(choice_));
    }
}

void MaterialPreview::UpdateKind() noexcept {
    if (choice_.shape == MaterialPreviewShape::Mesh && KindOf(choice_.mesh) != shownKind_) {
        Show(choice_);
    }
}

void MaterialPreview::UpdateAsset() noexcept {
    const AssetId asset = AssetToShow();
    if (asset == shownAsset_) {
        return;
    }

    shownAsset_ = asset;
    unknownFrames_ = 0;
    if (auto set = SetSlots(0, filledSlots_); !set) {
        Log::Error(LogEditorMaterial,
                   "The preview mesh could not switch to the material {Asset} ({Error})",
                   shownAsset_, ErrorCodeName(set.Error()));
    }
}

void MaterialPreview::UpdateSlots() noexcept {
    // 메시가 로드돼야 슬롯 수를 안다(새 판이 와서 늘 수도 있다).
    const EditorPreviewMeshState mesh = mesh_.Read();
    const usize slots =
        mesh.slots < ComponentMaterialSlotCount ? mesh.slots : usize{ComponentMaterialSlotCount};
    if (slots <= filledSlots_) {
        return;
    }

    if (auto set = SetSlots(filledSlots_, slots); !set) {
        Log::Warning(LogEditorMaterial,
                     "The material could not be put on every slot of the preview mesh ({Error})",
                     ErrorCodeName(set.Error()));
    }

    // 실패해도 프레임마다 다시 하지 않는다.
    filledSlots_ = slots;
}

void MaterialPreview::UpdateProblem() noexcept {
    if ((isAdapting_ || isSwitchingNode_) && !applying_->IsUpdating() &&
        (scenes_ == nullptr || !scenes_->IsContentLoading())) {
        isAdapting_ = false;
        isSwitchingNode_ = false;
    }

    ScreenState screen;
    if (edited_.problem != MaterialPreviewProblem::None) {
        screen.problem = edited_.problem;
    } else if (applying_ != nullptr && shownAsset_.IsNull()) {
        screen.problem = FunctionProblem();
    } else if (isFlat_) {
        screen = ReadFlatScreen();
    } else if (IsDomainShown()) {
        screen = ReadMeshScreen();
    } else {
        screen.problem = MaterialPreviewProblem::Domain;
    }

    // 사본을 쓸 수 없는 머티리얼은 저장된 모습으로 보인다.
    screen.isOld =
        screen.isOld || (applying_ != nullptr && applying_->IsLive() && applying_->HasUnapplied() &&
                         shownAsset_ == document_->GetAssetId());
    viewport_->SetPreparing(screen.isPreparing);
    MaterialPreviewNotice notice = edited_.notice;
    if (notice != MaterialPreviewNotice::None) {
        // 창이 더 잘 안다.
    } else if (screen.isOld) {
        notice = MaterialPreviewNotice::OldVersion;
    } else if (applying_ != nullptr && !applying_->IsLive()) {
        notice = MaterialPreviewNotice::LiveUpdateOff;
    }

    if (notice != notice_) {
        notice_ = notice;
        viewport_->SetNotice(NoticeText(notice));
    }

    if (screen.problem != problem_) {
        problem_ = screen.problem;
        viewport_->SetProblem(ProblemText(problem_));
    }
}

MaterialPreview::ScreenState MaterialPreview::ReadMeshScreen() noexcept {
    ScreenState screen;
    const EditorPreviewMeshState mesh = mesh_.Read();
    MaterialRenderInfo info;
    const MaterialRenderCache* materials = scenes_ != nullptr ? scenes_->Materials() : nullptr;
    const bool isKnown = materials != nullptr && materials->Find(shownAsset_, info);
    // 모든 슬롯을 껐으면 편집 중인 머티리얼을 기다리지 않는다.
    const bool isWanted = !mesh.isLoaded || ShowsMaterial(mesh.slots);
    const bool isMissing = isWanted && materials != nullptr && !isKnown && mesh.isLoaded &&
                           !mesh.isPending && !scenes_->IsContentLoading();
    if (!isMissing) {
        unknownFrames_ = 0;
    } else if (unknownFrames_ < MaterialRequestFrames) {
        ++unknownFrames_;
    }

    if (meshMissing_ || (!mesh.isPending && !mesh.isLoaded)) {
        screen.problem = MaterialPreviewProblem::Mesh;
    } else if (isWanted && ((isKnown && info.state == MaterialRenderState::Failed) ||
                            unknownFrames_ == MaterialRequestFrames)) {
        screen.problem = MaterialPreviewProblem::Material;
    } else {
        screen.isOld = isWanted && isKnown && info.refreshFailed;
        // 셰이더가 서기 전에는 장면이 검거나 비어 보이고, 스킨 메시의 셰이더가 서기 전에는 기본
        // 머티리얼이 보인다 — 준비 중임을 알린다.
        screen.isPreparing = isWanted && materials != nullptr &&
                             (!isKnown || info.state != MaterialRenderState::Ready || isAdapting_ ||
                              isSwitchingNode_ || isDomainPending_);
    }

    return screen;
}

MaterialPreview::ScreenState MaterialPreview::ReadFlatScreen() const noexcept {
    if (!flat_) {
        // 까닭은 Build가 남겼다.
        return {.problem = MaterialPreviewProblem::Material};
    }

    const MaterialFlatImage& image = *flat_->Image();
    if (!(image.Asset() == shownAsset_)) {
        // 다음 Update가 보인다.
        return {.isPreparing = true};
    }

    return {.problem = ProblemOf(image.Problem()),
            .isOld = image.IsOld(),
            .isPreparing = image.Problem() == MaterialFlatProblem::None &&
                           (image.IsPreparing() || isSwitchingNode_ || isDomainPending_)};
}

Optional<Box<double>> MaterialPreview::TargetBounds() const noexcept {
    const EditorPreviewMeshState mesh = mesh_.Read();
    if (!mesh.isLoaded) {
        return {};
    }

    return Box<double>{mesh.bounds.origin - mesh.bounds.boxExtent,
                       mesh.bounds.origin + mesh.bounds.boxExtent};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
