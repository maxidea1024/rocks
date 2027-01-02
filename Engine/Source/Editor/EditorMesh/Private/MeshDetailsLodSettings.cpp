#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorMeshLog.h"
#include "MeshAssetName.h"
#include "MeshAssetOpen.h"
#include "MeshDetailsLayout.h"
#include "MeshDetailsStoredGroupNames.h"
#include "MeshFileImport.h"
#include "MeshLodSettings.h"
#include "MeshNotice.h"
#include "Extensions/MeshEditorExtensions.h"

#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PathPickerMode.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellPathDialogArgs.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Inspector/InspectorObjectEntryBox.h>

#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.h>
#include <MeshTools/SkeletalMeshLodPreset.h>
#include <MeshTools/SkeletalMeshLodPresetValues.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Popups/TextToolTip.h>

// 스킨 메시의 LOD 설정 에셋이다(Docs/Design/MeshAnimationAssets 6.9.3·6.9.4절 — UE
// FPersonaMeshDetails::OnLODSettingsSelected·OnSaveLODSettings·IsLODInfoEditingEnabled). 에셋이
// 정하는 LOD의 값은 메시가 열려 있는 동안 늘 에셋과 같다.
namespace rocks::editor {

namespace {

namespace mesh_details_lod_settings_file {

constexpr TextLiteral LodSettingsAssetText =
    Loc("MeshEditor.Details.LodSettings.Asset", "LOD Settings");
constexpr TextLiteral GenerateAssetText =
    Loc("MeshEditor.Details.LodSettings.GenerateAsset", "Generate Asset...");
constexpr TextLiteral GenerateAssetToolTipText =
    Loc("MeshEditor.Details.LodSettings.GenerateAssetToolTip",
        "Save the current LOD settings to a new asset and use it");
constexpr TextLiteral GenerateAssetTitleText =
    Loc("MeshEditor.Details.LodSettings.GenerateAssetTitle",
        "Create LOD Settings From Existing Settings");
constexpr TextLiteral AssetPathTakenText =
    Loc("MeshEditor.Details.LodSettings.AssetPathTaken", "An asset already exists at {Path}.");
constexpr TextLiteral GenerateFailedText = Loc("MeshEditor.Details.LodSettings.GenerateFailed",
                                               "The LOD settings asset could not be created.");

constexpr StringView SetLodSettingsTitle = "Set LOD Settings";
constexpr StringView FollowTitle = "Follow LOD Settings";
constexpr StringView GenerateAction = "generate the LOD settings asset";
// 새 에셋의 이름은 메시 이름에 이것을 붙인다(UE OnSaveLODSettings).
constexpr StringView NewAssetSuffix = "_LODSettings";
constexpr StringView GameFolder = "/Game";

// 에셋의 값을 메시에 쓰고 baked 원본을 버린 LOD를 dropped에 적는다. 실패하면 메시는 전의 값이다.
Result<bool> FollowSkeletalMeshLodPresets(SkeletalMesh& mesh,
                                          const SkeletalMeshLodSettings& settings,
                                          Span<const SkeletalLodGroupNames> groups,
                                          Array<LostClothBinding>& lost,
                                          Array<uint32>& dropped) noexcept {
    SkeletalMeshLodPresetValues before(lost.GetAllocator());
    if (auto copied = before.Copy(mesh); !copied) {
        return Result<bool>::Failure(copied.Error());
    }

    for (usize lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
        if (mesh.sourceLods[lod].hasBakedSource) {
            if (auto pushed = dropped.TryPushBack(static_cast<uint32>(lod)); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }
    }

    auto applied = ApplySkeletalMeshLodPresets(mesh, settings, groups, lost);
    if (!applied) {
        before.Swap(mesh);
        lost.Clear();
        dropped.Clear();
        return applied;
    }

    for (usize index = dropped.Size(); index-- > 0;) {
        if (mesh.sourceLods[dropped[index]].hasBakedSource) {
            (void)dropped.TryRemoveAt(index);
        }
    }

    return applied;
}

// 폴더 folder가 새 에셋을 만들 수 있는 /Game 아래인지다.
bool IsGameFolder(StringView folder) noexcept {
    const usize length = GameFolder.ByteCount();
    return folder.ByteCount() >= length && folder.SliceBytes(0, length) == GameFolder &&
           (folder.ByteCount() == length || folder.Data()[length] == '/');
}

} // namespace mesh_details_lod_settings_file

} // namespace

using namespace mesh_details_lod_settings_file;

// ---- 읽기 ----

ObjectHandle MeshDetailsLayout::LodSettingsAsset() const noexcept {
    ObjectHandle asset{};
    if (!started_ || kind_ != MeshEditorKind::Skeletal) {
        return asset;
    }

    const auto read =
        VisitMesh(false, MeshVisitor::CreateLambda([&asset](const MeshView& view) noexcept {
                      asset = view.skeletalMesh->lodSettings.Handle();
                      return Result<bool>::Success(true);
                  }));
    if (!read) {
        Warn("read the LOD settings asset", read.Error());
    }

    return asset;
}

usize MeshDetailsLayout::LockedLods() const noexcept {
    // 에셋을 읽지 못하면 잠그지 않는다. 까닭은 FollowLodSettings가 남긴다.
    const auto locked = target_.CountLockedLods();
    return locked ? locked.Value() : 0;
}

bool MeshDetailsLayout::IsLodLocked(uint32 lod) const noexcept {
    return lod < LockedLods();
}

// ---- 에셋 따라가기 ----

void MeshDetailsLayout::OnTransactionEvent(const TransactionEvent& event) noexcept {
    if (event.kind == TransactionEventKind::HistoryChanged ||
        event.kind == TransactionEventKind::Unrecorded) {
        FollowLodSettings();
    }
}

void MeshDetailsLayout::OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept {
    (void)history;
    (void)id;
    if (!started_ || followingLodSettings_ || kind_ != MeshEditorKind::Skeletal || !CanEdit()) {
        return;
    }

    const SharedPtr<MeshDetailsLayout> keep = WeakFromThis().Lock();
    const ObjectHandle asset = LodSettingsAsset();
    if (asset.IsNull()) {
        return;
    }

    // 실패하면 Transaction이 닫힌 뒤 FollowLodSettings가 다시 맞춘다.
    followingLodSettings_ = true;
    const auto followed = CopyFromLodSettings(asset, FollowWrite::Recorded);
    followingLodSettings_ = false;
    ReportFollowError(followed ? ErrorCode::None : followed.Error());
}

void MeshDetailsLayout::FollowLodSettings() noexcept {
    if (!started_ || followingLodSettings_ || kind_ != MeshEditorKind::Skeletal) {
        return;
    }

    // 쓰는 동안 오는 알림이 이 창을 놓을 수 있다.
    const SharedPtr<MeshDetailsLayout> keep = WeakFromThis().Lock();
    const ObjectHandle asset = LodSettingsAsset();
    ErrorCode error = ErrorCode::None;
    if (!asset.IsNull() && CanEdit()) {
        followingLodSettings_ = true;
        const auto followed = CopyFromLodSettings(asset, FollowWrite::Unrecorded);
        followingLodSettings_ = false;
        error = followed ? ErrorCode::None : followed.Error();
        if (!started_) {
            return;
        }
    }

    ReportFollowError(error);
    SyncLockedLods();
}

void MeshDetailsLayout::ReportFollowError(ErrorCode error) noexcept {
    if (error == ErrorCode::Busy) {
        return;
    }

    if (error != ErrorCode::None && error != followError_) {
        Warn("copy the values of the LOD settings asset", error);
    }

    followError_ = error;
}

Result<void> MeshDetailsLayout::CopyFromLodSettings(ObjectHandle asset, FollowWrite how) noexcept {
    TransactionHistory& history = document_->History();
    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    // 메시와 에셋을 함께 빌려 use를 부른다.
    using PairReader = Delegate<Result<bool>(SkeletalMesh&, const SkeletalMeshLodSettings&)>;
    const auto readBoth = [&](const MeshView& view, const PairReader& use) noexcept {
        SkeletalMesh& mesh = *view.skeletalMesh;
        return ReadMeshLodSettings(registry, access, asset,
                                   MeshLodSettingsReader::CreateLambda(
                                       [&](const SkeletalMeshLodSettings& settings) noexcept {
                                           return use.Execute(mesh, settings);
                                       }));
    };

    bool changesReduction = false;
    bool hasCloth = false;
    const auto stale = VisitMesh(
        false, MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
            hasCloth = !view.skeletalMesh->clothing.IsEmpty();
            return readBoth(
                view,
                PairReader::CreateLambda(
                    [&](SkeletalMesh& mesh, const SkeletalMeshLodSettings& settings) noexcept {
                        changesReduction = SkeletalMeshLodPresetsChangeReduction(mesh, settings);
                        return SkeletalMeshLodPresetsDiffer(mesh, settings);
                    }));
        }));
    if (!stale || !stale.Value()) {
        return stale ? Result<void>::Success() : Result<void>::Failure(stale.Error());
    }

    // 축소 설정이 그대로면 섹션 번호도 그대로라 원본을 열 일이 없다.
    StoredGroupNames groups(allocator_);
    if (changesReduction) {
        if (auto read = ReadStoredGroupNames(groups); !read) {
            return read;
        }
    }

    const StringView fields[] = {"sourceLods", "sectionInfo", "minLod", "clothing"};
    const Span<const StringView> used(fields, hasCloth ? 4 : 3);
    Array<LostClothBinding> lost(allocator_);
    Array<uint32> droppedBakes(allocator_);
    const PairReader write = PairReader::CreateLambda(
        [&](SkeletalMesh& mesh, const SkeletalMeshLodSettings& settings) noexcept {
            return FollowSkeletalMeshLodPresets(mesh, settings, groups.lods.View(), lost,
                                                droppedBakes);
        });
    const MeshVisitor apply = MeshVisitor::CreateLambda(
        [&](const MeshView& view) noexcept { return readBoth(view, write); });
    const bool recorded = how == FollowWrite::Recorded;
    auto written =
        recorded ? target_.Edit(used, FollowTitle, apply) : target_.EditUnrecorded(used, apply);
    if (!written || !started_) {
        return written;
    }

    WarnUnboundCloths(allocator_, target_, *registry.Names(), lost.View());
    if (!recorded) {
        for (const uint32 lod : droppedBakes) {
            Log::Warning(LogEditorMesh,
                         "The LOD settings asset changed the reduction of LOD {Lod}, so its baked "
                         "geometry was dropped; undo cannot bring it back",
                         lod);
        }
    }

    return written;
}

void MeshDetailsLayout::SyncLockedLods() noexcept {
    const usize locked = LockedLods();
    if (locked == shownLockedLods_) {
        return;
    }

    shownLockedLods_ = locked;
    for (usize index = stagedSettings_.Size(); index-- > 0;) {
        const uint32 lod = stagedSettings_[index].target;
        if (lod >= locked) {
            continue;
        }

        Log::Warning(LogEditorMesh,
                     "The unapplied reduction settings of LOD {Lod} were dropped because the LOD "
                     "settings asset sets that LOD",
                     lod);
        (void)stagedSettings_.TryRemoveAt(index);
        SyncSettings(lod);
    }

    SyncApplyButtons();
    refresh_.Request();
}

// ---- 지정 ----

void MeshDetailsLayout::SetLodSettings(ObjectHandle asset) noexcept {
    if (!started_) {
        return;
    }

    if (kind_ != MeshEditorKind::Skeletal || !CanEdit()) {
        Warn("change the LOD settings asset", ErrorCode::PermissionDenied);
        return;
    }

    if (asset == LodSettingsAsset()) {
        return;
    }

    ObjectRegistry& registry = document_->History().Registry();
    const ObjectAccessContext& access = document_->History().Access();
    if (asset.IsNull()) {
        const StringView fields[] = {"lodSettings"};
        Edit(fields, SetLodSettingsTitle,
             MeshVisitor::CreateLambda([&](const MeshView& view) noexcept {
                 auto set = registry.SetReference(access, mesh_, view.skeletalMesh->lodSettings,
                                                  ObjectHandle{});
                 return set ? Result<bool>::Success(true) : Result<bool>::Failure(set.Error());
             }));
        return;
    }

    if (extensions_ != nullptr && !extensions_->BeforeMeshEdit(SetLodSettingsTitle)) {
        return;
    }

    // 참조를 먼저 쓴다. 값을 쓰다 실패해도 FollowLodSettings가 다시 맞춘다.
    const StringView fields[] = {"lodSettings", "minLod"};
    (void)EditSkeletalLods(
        SetLodSettingsTitle,
        SkeletalLodWrite::CreateLambda([&](SkeletalMesh& mesh,
                                           Span<const SkeletalLodGroupNames> groups,
                                           Array<LostClothBinding>& lost) noexcept {
            auto set = registry.SetReference(access, mesh_, mesh.lodSettings, asset);
            if (!set) {
                return Result<bool>::Failure(set.Error());
            }

            auto applied = ReadMeshLodSettings(
                registry, access, asset,
                MeshLodSettingsReader::CreateLambda(
                    [&](const SkeletalMeshLodSettings& settings) noexcept {
                        return ApplySkeletalMeshLodPresets(mesh, settings, groups, lost);
                    }));
            // 값이 이미 같아도 참조는 바뀌었다.
            return applied ? Result<bool>::Success(true) : Move(applied);
        }),
        fields);
}

// ---- 새 에셋 ----

Result<void> MeshDetailsLayout::SuggestLodSettingsPath(String& folder,
                                                       String& name) const noexcept {
    if (assets_.assets == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String path(allocator_);
    if (auto read = MeshAssetPath(*assets_.assets, mesh_, path); !read) {
        return read;
    }

    auto parsed = ParseLogicalPath(allocator_, path.View());
    if (!parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    // 엔진이나 플러그인의 메시 옆에는 만들 수 없다.
    const StringView own = parsed.Value().Directory();
    auto named = folder.TryAssign(IsGameFolder(own) ? own : GameFolder);
    if (named) {
        named = name.TryAssign(parsed.Value().Name());
    }

    return named ? name.TryAppend(NewAssetSuffix) : Move(named);
}

void MeshDetailsLayout::GenerateLodSettings() noexcept {
    if (!started_) {
        return;
    }

    if (kind_ != MeshEditorKind::Skeletal || !CanEdit() || LodCount() == 0) {
        Warn(GenerateAction, ErrorCode::InvalidArgument);
        return;
    }

    String folder(allocator_);
    String name(allocator_);
    LodSettingsPathReply reply =
        LodSettingsPathReply::CreateLambda([weak = WeakFromThis()](StringView path) noexcept {
            if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                layout->CreateLodSettings(path);
            }
        });
    auto asked = SuggestLodSettingsPath(folder, name);
    if (asked && lodSettingsPathHook_.IsBound()) {
        lodSettingsPathHook_.Execute(folder.View(), name.View(), Move(reply));
        return;
    }

    if (asked) {
        const SharedPtr<ui::Button> from = generateLodSettingsButton_.Lock();
        asked = from && assets_.browsing != nullptr
                    ? assets_.browsing->OpenPathDialog(*from,
                                                       {.title = Text(GenerateAssetTitleText),
                                                        .mode = PathPickerMode::AssetName,
                                                        .defaultFolder = folder.View(),
                                                        .defaultName = name.View()},
                                                       Move(reply))
                    : Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!asked) {
        ReportLodSettingsFailure(Text(GenerateFailedText), name.View(), asked.Error());
    }
}

void MeshDetailsLayout::CreateLodSettings(StringView path) noexcept {
    if (!started_ || assets_.assets == nullptr) {
        return;
    }

    // 대화상자는 색인만 본다. 만들기는 차 있는 경로에 번호를 붙이므로 먼저 거른다.
    EditorAssetSession& session = *assets_.assets;
    AssetOperationReport report(allocator_);
    const auto isFree = session.IsPathAvailable(path, report);
    if (isFree && !isFree.Value()) {
        ReportLodSettingsFailure(
            Text::Format(AssetPathTakenText, {{"Path", Text::FromValue(path)}}), path,
            ErrorCode::AlreadyExists);
        return;
    }

    auto created = isFree ? Result<void>::Success() : Result<void>::Failure(isFree.Error());
    if (created) {
        const auto init = AssetCreateInitializer::CreateLambda(
            [this](const AssetCreateInitArgs& args) noexcept -> Result<void> {
                auto borrowed = args.packages.Registry().ResolveForWrite<SkeletalMeshLodSettings>(
                    args.packages.Access(), args.object);
                if (!borrowed) {
                    return Result<void>::Failure(borrowed.Error());
                }

                auto settings = borrowed.Value().Get();
                if (!settings) {
                    return Result<void>::Failure(settings.Error());
                }

                const auto made = VisitMesh(
                    false, MeshVisitor::CreateLambda([&settings](const MeshView& view) noexcept {
                        auto copied =
                            MakeSkeletalMeshLodPresets(*view.skeletalMesh, *settings.Value());
                        return copied ? Result<bool>::Success(true)
                                      : Result<bool>::Failure(copied.Error());
                    }));
                return made ? Result<void>::Success() : Result<void>::Failure(made.Error());
            });
        created =
            session.CreateAsset(path, ObjectTypeIdOf<SkeletalMeshLodSettings>(), init, report);
    }

    if (!created) {
        ReportLodSettingsFailure(Text(GenerateFailedText), path, created.Error());
        return;
    }

    Log::Info(LogEditorMesh, "Created the LOD settings asset '{Path}'", report.path.View());
    const auto asset = OpenMeshAsset(allocator_, session.Packages(), report.id);
    if (!asset) {
        Warn("use the new LOD settings asset", asset.Error());
        return;
    }

    SetLodSettings(asset.Value());
}

void MeshDetailsLayout::ReportLodSettingsFailure(Text&& notice, StringView path,
                                                 ErrorCode error) noexcept {
    Log::Warning(LogEditorMesh, "The LOD settings asset '{Path}' was not created: {Error}", path,
                 ErrorCodeName(error));
    ShowMeshNotice(allocator_, window_, Move(notice));
}

// ---- 행 ----

Result<void> MeshDetailsLayout::HideLodSettingsFields(InspectorLayoutBuilder& layout) noexcept {
    for (const StringView field : {StringView("lodSettings"), StringView("minLod")}) {
        if (auto hidden = layout.HideField(field); !hidden) {
            return hidden;
        }
    }

    return Result<void>::Success();
}

Result<void> MeshDetailsLayout::AddLodSettingsAssetRows(InspectorLayoutBuilder& layout) noexcept {
    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    // 필드를 잇지 않는다. 필드의 되돌리기와 붙여넣기는 참조만 써서 LOD 값이 따로 움직인다.
    InspectorCustomRow asset;
    asset.tag = "LODSettingsAsset";
    asset.name = Text(LodSettingsAssetText);
    asset.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MeshDetailsLayout> self = weak.Lock();
        return self && self->CanEdit();
    });
    asset.makeValue = InspectorRowFactory::CreateLambda([weak](Allocator& allocator) noexcept {
        const SharedPtr<MeshDetailsLayout> self = weak.Lock();
        return self ? self->MakeLodSettingsAssetCell(allocator)
                    : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    });
    if (auto added = layout.AddCustomRow(LodSettingsCategory, Move(asset)); !added) {
        return added;
    }

    InspectorCustomRow minimum;
    minimum.tag = "MinLOD";
    minimum.field = "minLod";
    minimum.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<MeshDetailsLayout> self = weak.Lock();
        return self && self->LodSettingsAsset().IsNull();
    });
    return layout.AddCustomRow(LodSettingsCategory, Move(minimum));
}

Result<SharedPtr<ui::Element>>
MeshDetailsLayout::MakeLodSettingsAssetCell(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    const WeakPtr<MeshDetailsLayout> weak = WeakFromThis();
    auto generate = MakeButtonCell(allocator, Text(GenerateAssetText),
                                   Delegate<void()>::CreateLambda([weak]() noexcept {
                                       if (const SharedPtr<MeshDetailsLayout> self = weak.Lock()) {
                                           self->GenerateLodSettings();
                                       }
                                   }));
    if (!generate) {
        return ElementResult::Failure(generate.Error());
    }

    ui::Button& button = *generate.Value().button;
    button.SetEnabled(CanEdit() && LodCount() > 0);
    if (auto tip =
            ui::SetTextToolTip(button, allocator, rowUi_.shaper, Text(GenerateAssetToolTipText));
        !tip) {
        return ElementResult::Failure(tip.Error());
    }

    auto box = InspectorObjectEntryBox::Make(
        allocator, rowUi_,
        {.allowedType = ObjectTypeIdOf<SkeletalMeshLodSettings>(),
         .current = Delegate<ObjectHandle()>::CreateLambda([weak]() noexcept {
             const SharedPtr<MeshDetailsLayout> self = weak.Lock();
             return self ? self->LodSettingsAsset() : ObjectHandle{};
         }),
         .onChanged =
             Delegate<void(ObjectHandle)>::CreateLambda([weak](ObjectHandle asset) noexcept {
                 if (const SharedPtr<MeshDetailsLayout> self = weak.Lock()) {
                     self->SetLodSettings(asset);
                 }
             }),
         .allowClear = true,
         .customContent = generate.Value().holder});
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    lodSettingsBox_ = box.Value();
    generateLodSettingsButton_ = generate.Value().button;
    return ElementResult::Success(box.Value());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
