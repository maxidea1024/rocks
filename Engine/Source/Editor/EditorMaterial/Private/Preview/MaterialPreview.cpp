#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPreview.h"

#include "../Apply/MaterialApplyFlow.h"
#include "../EditorMaterialLog.h"
#include "MaterialEditorPreferences.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Localization/Loc.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>

// 머티리얼 편집기의 미리보기다(Docs/Design/MaterialEditor 6장).
namespace rocks::editor {

namespace {

constexpr StringView MaterialPreviewWorldName = "MaterialPreview";
constexpr TextLiteral MaterialPreviewDomainText = Loc(
    "MaterialEditor.Preview.DomainNotSupported", "The preview supports Surface materials only.");
constexpr TextLiteral MaterialPreviewMaterialText =
    Loc("MaterialEditor.Preview.MaterialFailed",
        "The material could not be shown. See the Output Log for details.");
constexpr TextLiteral MaterialPreviewMeshText =
    Loc("MaterialEditor.Preview.MeshFailed",
        "The preview mesh could not be shown. See the Output Log for details.");
constexpr TextLiteral MaterialPreviewOldText =
    Loc("MaterialEditor.Preview.OldVersion",
        "The latest changes could not be shown. See the Output Log for details.");
constexpr TextLiteral MaterialPreviewLiveOffText =
    Loc("MaterialEditor.Preview.LiveUpdateOff", "Live Update is off.");
constexpr TextLiteral MaterialPreviewShadersText =
    Loc("MaterialEditor.Preview.Shaders", "Shaders: {Count}",
        {.note = "The number of compiled shaders of the material, shown over the preview."});
// 메시가 보인 뒤 렌더 캐시가 머티리얼을 받을 때까지 두는 프레임 수다(장면 연결은 다음 프레임에
// 요청한다). 그래도 없으면 요청이 실패한 것이다.
constexpr uint32 MaterialRequestFrames = 3;
// 처음 카메라 방향(도)이다(UE SMaterialEditorViewport.cpp MakeEditorViewportClient).
constexpr double MaterialPreviewPitch = -15.0;
constexpr double MaterialPreviewYaw = -90.0;
// Plane은 바닥에 누운 메시다. 앞면이 처음 카메라 쪽(+Y)을 보고 텍스처 위가 화면 위로 가게
// 세운다.
constexpr Rotator<double> MaterialPreviewPlaneRotation(0.0, 0.0, 90.0);

Text ProblemText(MaterialPreviewProblem problem) noexcept {
    switch (problem) {
    case MaterialPreviewProblem::Domain:
        return Text(MaterialPreviewDomainText);
    case MaterialPreviewProblem::Mesh:
        return Text(MaterialPreviewMeshText);
    case MaterialPreviewProblem::Material:
        return Text(MaterialPreviewMaterialText);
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
    case MaterialPreviewNotice::None:
        break;
    }

    return Text();
}

// 미리보기 메시의 로드 상태다.
struct PreviewMeshState {
    bool isPending = false;
    bool isLoaded = false;
    usize slots = 0;
};

uint64 SlotBit(usize slot) noexcept {
    return slot < ComponentMaterialSlotCount ? uint64{1} << slot : 0;
}

PreviewMeshState ReadMeshState(World& world, ObjectHandle component) noexcept {
    auto read = world.With<StaticMeshComponent>(component, [](StaticMeshComponent& value) noexcept {
        return PreviewMeshState{.isPending = value.IsMeshLoadPending(),
                                .isLoaded = value.HasLoadedMeshInfo(),
                                .slots = value.NumMaterials()};
    });
    return read ? read.Value() : PreviewMeshState{};
}

} // namespace

MaterialPreview::MaterialPreview(Allocator& allocator) noexcept : allocator_(allocator) {
}

MaterialPreview::~MaterialPreview() noexcept {
    Release();
}

Result<void> MaterialPreview::Build(const AssetEditorArgs& editor,
                                    MaterialEditorPreferences& preferences,
                                    const MaterialApplyFlow* applying) noexcept {
    const AssetDocument* document =
        editor.details.document != nullptr ? editor.details.document->AsAssetDocument() : nullptr;
    if (document == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    document_ = document;
    material_ = editor.details.object;
    applying_ = applying;
    shownAsset_ = applying != nullptr ? applying->ShownAsset() : document->GetAssetId();
    assets_ = editor.details.assets;
    browsing_ = editor.details.browsing;
    scenes_ = editor.preview.scenes;
    preferences_ = &preferences;
    thumbnails_ = editor.details.thumbnails;
    shaper_ = editor.details.shaper;
    slots_ = preferences.Values().previewSlots;
    seenRevision_ = document->Revision();
    auto edited = ReadEdited();
    if (!edited) {
        return Result<void>::Failure(edited.Error());
    }

    edited_ = edited.Value();
    choice_ = InitialMaterialPreviewChoice(edited_.mesh, preferences.Values());
    auto viewport = SharedPtr<EditorPreviewViewport>::TryMake(
        allocator_, allocator_, editor.details.shaper,
        EditorPreviewViewportArgs{.scenes = editor.preview.scenes,
                                  .commands = editor.preview.commands,
                                  .menus = editor.preview.menus,
                                  .initialPitch = MaterialPreviewPitch,
                                  .initialYaw = MaterialPreviewYaw});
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
        component_ = {};
        scene_.Reset();
        viewport_->SetProblem(Text(MaterialPreviewMaterialText));
        return Result<void>::Success();
    }

    host_ = editor.preview.worlds;
    MaterialPreview* self = this;
    viewport_->SetTargetBounds(EditorPreviewViewport::TargetBounds::CreateLambda(
        [self]() noexcept { return self->TargetBounds(); }));
    viewport_->SetScene(scene_.Get());
    Show(choice_);
    return Result<void>::Success();
}

Result<void> MaterialPreview::BuildScene(const AssetEditorArgs& editor) noexcept {
    const AssetPreviewProfile fallback(allocator_);
    const AssetPreviewProfile* profile = ConfiguredPreviewProfile(editor.preview.settings);
    auto scene =
        EditorPreviewScene::Create(allocator_, *editor.preview.worlds, MaterialPreviewWorldName,
                                   profile != nullptr ? *profile : fallback);
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    scene_ = Move(scene.Value());
    World& world = scene_->GetWorld();
    auto actor = world.SpawnActor<StaticMeshActor>();
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto component =
        world.With<StaticMeshActor>(actor.Value(), [](StaticMeshActor& value) noexcept {
            return value.StaticMeshComponentHandle();
        });
    if (!component) {
        return Result<void>::Failure(component.Error());
    }

    component_ = component.Value();
    return SetSlots(0, 1);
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
    }

    component_ = {};
    scene_.Reset();
    document_ = nullptr;
    assets_ = nullptr;
    browsing_ = nullptr;
    thumbnails_ = nullptr;
    scenes_ = nullptr;
    preferences_ = nullptr;
    applying_ = nullptr;
}

Result<MaterialPreview::EditedValues> MaterialPreview::ReadEdited() const noexcept {
    const TransactionHistory& history = document_->History();
    auto material = history.Registry().Resolve<Material>(history.Access(), material_);
    if (!material) {
        return Result<EditedValues>::Failure(material.Error());
    }

    auto pointer = material.Value().Get();
    if (!pointer) {
        return Result<EditedValues>::Failure(pointer.Error());
    }

    return Result<EditedValues>::Success(
        {.mesh = pointer.Value()->preview.mesh.assetId,
         .isSurface = pointer.Value()->traits.domain == MaterialDomain::Surface});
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
    ChangeSlots(isShown ? slots_ | SlotBit(slot) : slots_ & ~SlotBit(slot));
}

void MaterialPreview::ShowAllSlots(bool isShown) noexcept {
    uint64 slots = slots_;
    for (usize slot = 0; slot < SlotCount(); ++slot) {
        slots = isShown ? slots | SlotBit(slot) : slots & ~SlotBit(slot);
    }

    ChangeSlots(slots);
}

usize MaterialPreview::SlotCount() const noexcept {
    return scene_ ? ReadMeshState(scene_->GetWorld(), component_).slots : 0;
}

Result<void> MaterialPreview::ReadSlots(Array<MaterialPreviewSlot>& out) const noexcept {
    return scene_ ? ReadMaterialPreviewSlots(scene_->GetWorld(), component_, out)
                  : Result<void>::Failure(ErrorCode::NotReady);
}

void MaterialPreview::ChangeSlots(uint64 slots) noexcept {
    if (preferences_ == nullptr || slots == slots_) {
        return;
    }

    slots_ = slots;
    // 저장하지 못한 까닭은 preferences가 남긴다.
    (void)preferences_->SetPreviewSlots(slots);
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
    meshMissing_ = mesh.IsNull();
    filledSlots_ = 1;
    SoftObjectRef<StaticMesh> reference(allocator_);
    Result<void> shown = meshMissing_ ? Result<void>::Success() : reference.TryAssign(mesh, {});
    if (shown) {
        const Quatd rotation = choice.shape == MaterialPreviewShape::Plane
                                   ? MaterialPreviewPlaneRotation.ToQuaternion()
                                   : Quatd::Identity();
        shown = scene_->GetWorld().With<StaticMeshComponent>(
            component_, [&reference, &rotation](StaticMeshComponent& value) noexcept {
                if (auto turned = value.SetRelativeRotation(rotation); !turned) {
                    return turned;
                }

                return value.SetStaticMesh(reference);
            });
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

Result<void> MaterialPreview::SetSlots(usize first, usize count) noexcept {
    SoftObjectRef<MaterialBase> edited(allocator_);
    if (auto assigned = edited.TryAssign(shownAsset_, {}); !assigned) {
        return assigned;
    }

    // 빈 참조면 메시의 원래 머티리얼이 보인다.
    const SoftObjectRef<MaterialBase> original(allocator_);
    return scene_->GetWorld().With<StaticMeshComponent>(
        component_, [&](StaticMeshComponent& value) noexcept {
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

void MaterialPreview::UpdateFrame(double) noexcept {
    ReadDocument();
    UpdateAsset();
    UpdateSlots();
    UpdateProblem();
}

void MaterialPreview::ReadDocument() noexcept {
    if (document_->Revision() == seenRevision_) {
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

    const bool isMeshChanged = !(edited.Value().mesh == edited_.mesh);
    edited_ = edited.Value();
    if (isMeshChanged) {
        Show(InitialMaterialPreviewChoice(edited_.mesh, preferences_->Values()));
    }
}

void MaterialPreview::UpdateAsset() noexcept {
    if (applying_ == nullptr || applying_->ShownAsset() == shownAsset_) {
        return;
    }

    shownAsset_ = applying_->ShownAsset();
    unknownFrames_ = 0;
    if (auto set = SetSlots(0, filledSlots_); !set) {
        Log::Error(LogEditorMaterial,
                   "The preview mesh could not switch to the material {Asset} ({Error})",
                   shownAsset_, ErrorCodeName(set.Error()));
    }
}

void MaterialPreview::UpdateSlots() noexcept {
    // 메시가 로드돼야 슬롯 수를 안다(새 판이 와서 늘 수도 있다).
    const PreviewMeshState mesh = ReadMeshState(scene_->GetWorld(), component_);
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
    MaterialPreviewProblem problem = MaterialPreviewProblem::None;
    bool isOld = false;
    bool isPreparing = false;
    if (!edited_.isSurface) {
        problem = MaterialPreviewProblem::Domain;
    } else {
        const PreviewMeshState mesh = ReadMeshState(scene_->GetWorld(), component_);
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
            problem = MaterialPreviewProblem::Mesh;
        } else if (isWanted && ((isKnown && info.state == MaterialRenderState::Failed) ||
                                unknownFrames_ == MaterialRequestFrames)) {
            problem = MaterialPreviewProblem::Material;
        } else {
            isOld = isWanted && isKnown && info.refreshFailed;
            // 셰이더가 서기 전에는 장면이 검거나 비어 보인다 — 준비 중임을 알린다.
            isPreparing = isWanted && materials != nullptr &&
                          (!isKnown || info.state != MaterialRenderState::Ready);
        }
    }

    // 사본을 쓸 수 없는 머티리얼은 저장된 모습으로 보인다.
    isOld = isOld || (applying_ != nullptr && applying_->IsLive() && applying_->HasUnapplied() &&
                      shownAsset_ == document_->GetAssetId());
    viewport_->SetPreparing(isPreparing);
    MaterialPreviewNotice notice = MaterialPreviewNotice::None;
    if (isOld) {
        notice = MaterialPreviewNotice::OldVersion;
    } else if (applying_ != nullptr && !applying_->IsLive()) {
        notice = MaterialPreviewNotice::LiveUpdateOff;
    }

    if (notice != notice_) {
        notice_ = notice;
        viewport_->SetNotice(NoticeText(notice));
    }

    if (problem == problem_) {
        return;
    }

    const bool wasHidden = problem_ == MaterialPreviewProblem::Domain;
    const bool isHidden = problem == MaterialPreviewProblem::Domain;
    problem_ = problem;
    viewport_->SetProblem(ProblemText(problem));
    if (wasHidden != isHidden) {
        auto set = scene_->GetWorld().With<StaticMeshComponent>(
            component_, [isHidden](StaticMeshComponent& value) noexcept {
                value.SetVisibility(!isHidden);
                return Result<void>::Success();
            });
        if (!set) {
            Log::Warning(LogEditorMaterial, "The preview mesh could not be {State} ({Error})",
                         isHidden ? StringView("hidden") : StringView("shown"),
                         ErrorCodeName(set.Error()));
        }
    }
}

Optional<Box<double>> MaterialPreview::TargetBounds() const noexcept {
    auto read = scene_->GetWorld().With<StaticMeshComponent>(
        component_, [](StaticMeshComponent& value) noexcept {
            if (!value.HasLoadedMeshInfo()) {
                return Optional<Box<double>>();
            }

            const ComponentBounds bounds = value.Bounds();
            return Optional<Box<double>>(
                Box<double>{bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent});
        });
    return read ? read.Value() : Optional<Box<double>>();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
