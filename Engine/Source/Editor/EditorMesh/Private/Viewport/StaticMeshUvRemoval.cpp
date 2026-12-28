#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "StaticMeshUvRemoval.h"

#include "../EditorMeshLog.h"
#include "../MeshAssetName.h"
#include "../MeshNotice.h"
#include "MeshDrawSource.h"
#include "StaticMeshViewTool.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Loc.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshTools/MeshUvEditing.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace static_mesh_uv_removal_file {

namespace {

constexpr StringView RemoveTitle = "Remove UV Channel";
constexpr TextLiteral RemoveQuestionText =
    Loc("StaticMeshEditor.Uv.RemoveQuestion",
        "Please confirm removal of UV Channel {Channel} from LOD {Lod} of {Name}?");
constexpr TextLiteral LightmapSourceText =
    Loc("StaticMeshEditor.Uv.LightmapSource",
        "UV Channel {Channel} is currently used as source for lightmap UVs. Please change the "
        "\"Source Lightmap Index\" value or disable \"Generate Lightmap UVs\" in the Build "
        "Settings.");
constexpr TextLiteral LightmapDestinationText =
    Loc("StaticMeshEditor.Uv.LightmapDestination",
        "UV Channel {Channel} is currently used as destination for lightmap UVs. Please change "
        "the \"Destination Lightmap Index\" value or disable \"Generate Lightmap UVs\" in the "
        "Build Settings.");
constexpr TextLiteral RemoveFailedText =
    Loc("StaticMeshEditor.Uv.RemoveFailed", "The UV channel could not be removed.");
constexpr TextLiteral RemoveStaleText =
    Loc("StaticMeshEditor.Uv.RemoveStale",
        "The mesh changed while the question was open, so the UV channel was not removed.");

} // namespace

} // namespace static_mesh_uv_removal_file

using namespace static_mesh_uv_removal_file;

StaticMeshUvRemoval::StaticMeshUvRemoval(Allocator& allocator) noexcept
    : allocator_(allocator), platform_{.readClipboardText = &platform::ReadClipboardText,
                                       .writeClipboardText = &platform::WriteClipboardText} {
}

StaticMeshUvRemoval::~StaticMeshUvRemoval() noexcept {
    Release();
}

Result<void> StaticMeshUvRemoval::Start(StartArgs&& args) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const AssetDocument* const asset =
        args.document != nullptr ? args.document->AsAssetDocument() : nullptr;
    if (asset == nullptr || args.commands == nullptr || args.assets == nullptr ||
        args.view == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    asset_ = asset->GetAssetId();
    target_.Set(MeshEditorKind::Static, *args.document, *args.commands, args.mesh);
    args_ = Move(args);
    started_ = true;
    return Result<void>::Success();
}

void StaticMeshUvRemoval::Release() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    CloseMeshDialog(dialog_);
    target_.Reset();
    args_ = {};
}

void StaticMeshUvRemoval::Fail(ErrorCode error) noexcept {
    Log::Warning(LogEditorMesh, "The UV channel could not be removed: {Error}",
                 ErrorCodeName(error));
    ShowMeshNotice(allocator_, args_.window, Text(RemoveFailedText));
}

// ---- 지울 채널 ----

UvRemovalState StaticMeshUvRemoval::State() const noexcept {
    Target target;
    return FindTarget(target);
}

UvRemovalState StaticMeshUvRemoval::FindTarget(Target& out) const noexcept {
    if (!started_ || !target_.CanEdit() || !args_.view->Views().UvChannel().HasValue()) {
        return UvRemovalState::Unavailable;
    }

    auto state = UvRemovalState::Unavailable;
    const auto visited = target_.Visit(
        false, MeshVisitor::CreateLambda([this, &state, &out](const MeshView& view) noexcept {
            state = FindTargetIn(*view.staticMesh, out);
            return Result<bool>::Success(false);
        }));
    return visited ? state : UvRemovalState::Unavailable;
}

AssetShownState StaticMeshUvRemoval::ShownState() const noexcept {
    return args_.shownState.IsBound() ? args_.shownState.Execute() : AssetShownState::SavedOnly;
}

UvRemovalState StaticMeshUvRemoval::FindTargetIn(const StaticMesh& mesh,
                                                 Target& out) const noexcept {
    const Optional<MeshDrawInfo> drawn = args_.view->DrawInfo();
    const NamePool* const names = args_.document->History().Registry().Names();
    if (!drawn.HasValue() || names == nullptr) {
        return UvRemovalState::Unavailable;
    }

    // 화면의 메시가 문서와 다르면 LOD와 채널의 번호가 어긋날 수 있다.
    const AssetShownState shown = ShownState();
    if (shown == AssetShownState::Outdated) {
        return UvRemovalState::Outdated;
    }

    if (shown == AssetShownState::SavedOnly &&
        !AreStaticMeshSourcesSaved(args_.assets->Packages(), asset_, mesh)) {
        return UvRemovalState::Unsaved;
    }

    if (drawn.Value().lodCount != StaticMeshCookedLodCount(mesh)) {
        return UvRemovalState::Outdated;
    }

    const Optional<StaticMeshCookedLod> lod = FindStaticMeshCookedLod(mesh, drawn.Value().key.lod);
    if (!lod.HasValue() || !lod.Value().ReadsOwnSource()) {
        return UvRemovalState::Unavailable;
    }

    const StaticMeshSourceLod& source = mesh.sourceLods[lod.Value().sourceLod];
    const uint32 channels = MeshSourceUvChannels(source.source, *names);
    if (channels < 2) {
        return UvRemovalState::Unavailable;
    }

    // 새 메시를 쿠킹하지 못했으면 지운 채널이 아직 보인다. 지울 때마다 수가 줄므로 수로 안다.
    if (drawn.Value().uvChannels != StaticMeshCookedUvChannels(source.build, channels)) {
        return UvRemovalState::Outdated;
    }

    // 쿠킹할 때 만든 라이트맵 채널은 원본에 없다.
    const uint32 channel = args_.view->Views().UvChannel().Value();
    if (channel >= channels) {
        return UvRemovalState::Unavailable;
    }

    out = {.lod = lod.Value().sourceLod, .channel = channel};
    return UvRemovalState::Ready;
}

// ---- 묻기 ----

Result<Text> StaticMeshUvRemoval::Question(const Target& target,
                                           ui::AppMessageType& type) const noexcept {
    LightmapUvUse use = LightmapUvUse::None;
    const auto visited = target_.Visit(
        false, MeshVisitor::CreateLambda([&target, &use](const MeshView& view) noexcept {
            use = LightmapUseOfUvChannel(view.staticMesh->sourceLods[target.lod].build,
                                         target.channel);
            return Result<bool>::Success(false);
        }));
    if (!visited) {
        return Result<Text>::Failure(visited.Error());
    }

    if (use != LightmapUvUse::None) {
        type = ui::AppMessageType::Ok;
        const TextLiteral reason =
            use == LightmapUvUse::Source ? LightmapSourceText : LightmapDestinationText;
        return Result<Text>::Success(reason.Format({{"Channel", target.channel}}));
    }

    String name(allocator_);
    if (auto named = MeshAssetName(*args_.assets, args_.mesh, name); !named) {
        return Result<Text>::Failure(named.Error());
    }

    type = ui::AppMessageType::YesNo;
    return Result<Text>::Success(
        RemoveQuestionText.Format({{"Channel", target.channel},
                                   {"Lod", target.lod},
                                   {"Name", Text::FromValue(name.View())}}));
}

void StaticMeshUvRemoval::Ask() noexcept {
    Target target;
    // 이미 묻고 있으면 그 답을 기다린다.
    if (FindTarget(target) != UvRemovalState::Ready || (dialog_ && dialog_->IsOpen())) {
        return;
    }

    auto type = ui::AppMessageType::YesNo;
    auto message = Question(target, type);
    if (!message) {
        Fail(message.Error());
        return;
    }

    MeshDialogReply reply;
    if (type != ui::AppMessageType::Ok) {
        reply = MeshDialogReply::CreateLambda(
            [weak = WeakFromThis(), target,
             revision = args_.document->Revision()](bool accepted) noexcept {
                if (const SharedPtr<StaticMeshUvRemoval> removal = weak.Lock()) {
                    removal->Answer(target, revision, accepted);
                }
            });
    }

    if (auto shown = Show(type, Move(message.Value()), Move(reply)); !shown) {
        Fail(shown.Error());
    }
}

Result<void> StaticMeshUvRemoval::Show(ui::AppMessageType type, Text&& message,
                                       MeshDialogReply&& reply) noexcept {
    if (dialogHook_.IsBound()) {
        dialogHook_.Execute(type, message, Move(reply));
        return Result<void>::Success();
    }

    const SharedPtr<ui::DockManager> docks = args_.docks.Lock();
    if (!docks) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto dialog = OpenMeshDialog(allocator_,
                                 {.from = *docks,
                                  .shaper = args_.shaper,
                                  .platform = platform_,
                                  .type = type,
                                  .message = Move(message)},
                                 Move(reply));
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    dialog_ = Move(dialog.Value());
    return Result<void>::Success();
}

void StaticMeshUvRemoval::Answer(const Target& target, uint64 revision, bool accepted) noexcept {
    dialog_.Reset();
    if (!accepted || !started_) {
        return;
    }

    // 묻는 동안 실행 취소·다시 가져오기로 문서가 바뀌었으면 같은 번호가 다른 채널일 수 있다.
    if (args_.document->Revision() != revision) {
        Log::Warning(LogEditorMesh, "The mesh changed while the question was open; the UV channel "
                                    "was not removed");
        ShowMeshNotice(allocator_, args_.window, Text(RemoveStaleText));
        return;
    }

    if (auto removed = Remove(target); !removed) {
        Fail(removed.Error());
        return;
    }

    // 화면의 메시에는 지운 채널이 아직 있다.
    args_.view->Views().SetUvChannel({});
}

// ---- 지우기 ----

Result<void> StaticMeshUvRemoval::Remove(const Target& target) noexcept {
    TransactionHistory& history = args_.document->History();
    // 열린 Transaction 안에서 쓰면 바깥 기록에 섞이고, 실패했을 때 바깥 편집까지 취소한다.
    if (auto idle = history.CheckIdle(); !idle) {
        return idle;
    }

    if (auto entry = history.CheckCommandEntry(); !entry) {
        return entry;
    }

    const NamePool& names = *history.Registry().Names();
    EditorPackageSet& packages = args_.assets->Packages();
    BulkDataRef uvs;
    const auto stage = [&](const MeshView& view) noexcept -> Result<bool> {
        const MeshSourceData& source = view.staticMesh->sourceLods[target.lod].source;
        auto staged = StageUvsWithoutChannel(packages, asset_, names, source, target.channel);
        if (!staged) {
            return Result<bool>::Failure(staged.Error());
        }

        uvs = staged.Value();
        return Result<bool>::Success(false);
    };
    if (auto staged = target_.Visit(false, MeshVisitor::CreateLambda(stage)); !staged) {
        return Result<void>::Failure(staged.Error());
    }

    const auto unstage = [&packages, &uvs, this]() noexcept {
        if (auto dropped = packages.UnstageBulk(asset_, uvs); !dropped) {
            Log::Warning(LogEditorMesh, "The unused UV data could not be dropped: {Error}",
                         ErrorCodeName(dropped.Error()));
        }
    };

    // 기록이 도중에 실패하면 통째로 취소한다(명령만으로는 고친 값이 남을 수 있다).
    auto begun = history.Begin(RemoveTitle);
    if (!begun) {
        unstage();
        return Result<void>::Failure(begun.Error());
    }

    const StringView fields[] = {"sourceLods", "lightMapCoordinateIndex"};
    auto done = target_.Edit(
        fields, RemoveTitle,
        MeshVisitor::CreateLambda([&](const MeshView& view) noexcept -> Result<bool> {
            auto removed =
                RemoveStaticMeshUvChannel(*view.staticMesh, names, target.lod, target.channel, uvs);
            return removed ? Result<bool>::Success(true) : Result<bool>::Failure(removed.Error());
        }));
    if (done) {
        if (auto ended = history.End(begun.Value()); !ended) {
            Log::Error(LogEditorMesh, "The UV channel transaction could not be closed ({Error})",
                       ErrorCodeName(ended.Error()));
        }

        return done;
    }

    // 되돌리지 못했으면 메시가 새 UV를 가리킬 수 있으므로 bulk를 남긴다.
    if (CancelFailedEdit(history, begun.Value(), RemoveTitle)) {
        unstage();
    }

    return done;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
