#include "LevelViewportAssetDrop.h"

#include "../LevelEditorLog.h"
#include "LevelViewportDropLocation.h"

#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral AssetDropNoLevelReject =
    Loc("LevelEditor.AssetDrop.NoLevel", "Open a level to place assets.");
constexpr TextLiteral AssetDropTryoutReject =
    Loc("LevelEditor.AssetDrop.Tryout", "Stop the tryout to place assets.");
constexpr TextLiteral AssetDropFolderReject =
    Loc("LevelEditor.AssetDrop.Folder", "Folders cannot be placed in a level.");
constexpr TextLiteral AssetDropKindReject =
    Loc("LevelEditor.AssetDrop.Kind", "{Kind} assets cannot be placed in a level.");
constexpr TextLiteral AssetDropUnknownReject =
    Loc("LevelEditor.AssetDrop.Unknown", "This asset cannot be placed in a level.");

} // namespace

LevelViewportAssetDrop::LevelViewportAssetDrop(Allocator& allocator,
                                               LevelViewportAssetDropArgs&& args) noexcept
    : allocator_(allocator), args_(Move(args)), sceneSnap_(allocator), entries_(allocator) {
}

bool LevelViewportAssetDrop::IsTryoutRunning() const noexcept {
    return args_.tryout != nullptr && args_.tryout->IsTryoutInProgress();
}

Optional<Text> LevelViewportAssetDrop::RejectReason(const AssetDragOperation& drag) const noexcept {
    if (!args_.target.IsBound() || !args_.target.Execute().IsValid()) {
        return Optional<Text>(Text(AssetDropNoLevelReject));
    }

    if (IsTryoutRunning()) {
        return Optional<Text>(Text(AssetDropTryoutReject));
    }

    for (const AssetDragItem& item : drag.Items()) {
        if (item.asset.IsNull()) {
            return Optional<Text>(Text(AssetDropFolderReject));
        }

        if (args_.kinds != nullptr && args_.kinds->Placement(item.type) != nullptr) {
            continue;
        }

        const AssetKindDesc* kind = args_.kinds != nullptr ? args_.kinds->Find(item.type) : nullptr;
        return Optional<Text>(kind != nullptr ? Text::Format(AssetDropKindReject,
                                                             {{"Kind", kind->displayName.Clone()}})
                                              : Text(AssetDropUnknownReject));
    }

    return Optional<Text>();
}

ui::DragOverReply LevelViewportAssetDrop::Judge(AssetDragOperation& drag) const noexcept {
    Optional<Text> reason = RejectReason(drag);
    const ui::DragOverReply reply =
        reason.HasValue() ? ui::DragOverReply::Reject : ui::DragOverReply::Accept;
    drag.SetVerdict(reply, Move(reason));
    return reply;
}

bool LevelViewportAssetDrop::Drop(AssetDragOperation& drag, IntVec2 pixel) noexcept {
    // 끄는 사이 레벨이 닫히거나 Tryout이 시작됐을 수 있어 다시 판정한다.
    if (Judge(drag) != ui::DragOverReply::Accept) {
        return false;
    }

    if (auto pushed = Push(drag, pixel); !pushed) {
        Log::Warning(LogLevelEditor, "The dropped assets could not be placed ({Error})",
                     ErrorCodeName(pushed.Error()));
        return false;
    }

    return true;
}

Result<void> LevelViewportAssetDrop::Push(const AssetDragOperation& drag, IntVec2 pixel) noexcept {
    Entry entry{.request = nextRequest_, .pixel = pixel, .items = Array<Item>(allocator_)};
    for (const AssetDragItem& dragged : drag.Items()) {
        auto path = ParseLogicalPath(allocator_, dragged.path);
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        Item item{.asset = dragged.asset, .type = dragged.type, .name = String(allocator_)};
        if (auto named = item.name.TryAssign(path.Value().Name()); !named) {
            return named;
        }

        if (auto pushed = entry.items.TryPushBack(Move(item)); !pushed) {
            return pushed;
        }
    }

    if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
        return pushed;
    }

    ++nextRequest_;
    return Result<void>::Success();
}

void LevelViewportAssetDrop::PlaceWithoutScene(const EditorViewportCamera& camera,
                                               IntVec2 viewSize) noexcept {
    while (!entries_.IsEmpty()) {
        entries_[0].camera = camera;
        entries_[0].viewSize = viewSize;
        Finish(0, Optional<float>());
    }
}

Result<void> LevelViewportAssetDrop::Collect(const EditorViewportCamera& camera, IntVec2 viewSize,
                                             Array<render::EditorPickRequest>& out) noexcept {
    // 앞 프레임에 실렸지만 받아들여지지 않은 것은 다시 싣는다(LevelViewportPicking::Collect와
    // 같다).
    ReleaseLoaded();
    const usize before = out.Size();
    for (const Entry& entry : entries_) {
        if (entry.state == State::Sent) {
            continue;
        }

        render::EditorPickRequest request;
        request.request = entry.request;
        request.kind = render::EditorPickKind::Point;
        request.point = entry.pixel;
        if (auto pushed = out.TryPushBack(request); !pushed) {
            // 줄이기는 실패하지 않는다.
            (void)out.TryResize(before);
            return pushed;
        }
    }

    for (Entry& entry : entries_) {
        if (entry.state == State::Waiting) {
            entry.camera = camera;
            entry.viewSize = viewSize;
            entry.state = State::Loaded;
        }
    }

    return Result<void>::Success();
}

void LevelViewportAssetDrop::ReleaseLoaded() noexcept {
    for (Entry& entry : entries_) {
        if (entry.state == State::Loaded) {
            entry.state = State::Waiting;
        }
    }
}

void LevelViewportAssetDrop::NoteDrawn() noexcept {
    for (Entry& entry : entries_) {
        if (entry.state == State::Loaded) {
            entry.state = State::Sent;
        }
    }
}

bool LevelViewportAssetDrop::ApplyResult(const render::EditorPickResult& result) noexcept {
    if (result.request < FirstRequest) {
        return false;
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].request != result.request) {
            continue;
        }

        const bool rejected = result.status == render::EditorPickStatus::Rejected;
        if (rejected) {
            Log::Warning(LogLevelEditor, "The renderer could not find what is under the dropped "
                                         "assets; they are placed at the default distance under "
                                         "the cursor");
        }

        Finish(index, !rejected && result.depthValid ? Optional<float>(result.sceneDepth)
                                                     : Optional<float>());
        return true;
    }

    // 다시 실은 뒤 온 앞 결과이거나 레벨이 바뀌기 전의 것이다.
    Log::Debug(LogLevelEditor, "A picking result for unknown drop request {Request} was dropped",
               result.request);
    return true;
}

void LevelViewportAssetDrop::OnResultLost() noexcept {
    for (usize index = 0; index < entries_.Size();) {
        Entry& entry = entries_[index];
        if (entry.state != State::Sent) {
            ++index;
            continue;
        }

        if (entry.retried) {
            Log::Warning(LogLevelEditor, "The place under the dropped assets was lost twice; they "
                                         "are placed at the default distance under the cursor");
            Finish(index, Optional<float>());
            continue;
        }

        // 새 번호로 묻는다. 앞 요청의 결과가 늦게 와도 다른 카메라로 풀지 않는다.
        entry.request = nextRequest_++;
        entry.state = State::Waiting;
        entry.retried = true;
        ++index;
    }
}

void LevelViewportAssetDrop::Clear() noexcept {
    if (entries_.IsEmpty()) {
        return;
    }

    Log::Warning(LogLevelEditor, "{Count} asset drops were cancelled before they were placed",
                 entries_.Size());
    entries_.Clear();
}

void LevelViewportAssetDrop::Finish(usize index, const Optional<float>& depth) noexcept {
    // 배치 알림이 이 객체를 다시 부를 수 있어 먼저 뺀다.
    const Entry entry = Move(entries_[index]);
    (void)entries_.TryRemoveAt(index);
    Place(entry, LevelViewportDropLocation(entry.camera, entry.viewSize, entry.pixel, depth));
    ++finishedDrops_;
}

void LevelViewportAssetDrop::Place(const Entry& entry, const Vec3d& location) noexcept {
    const OutlinerEditTarget target = args_.target.Execute();
    const LevelDropPlace place =
        target.world != nullptr ? SnapLevelDrop(*target.world, sceneSnap_, args_.snapping,
                                                entry.camera, entry.viewSize, entry.pixel, location)
                                : LevelDropPlace{location, {}};
    Array<OutlinerAssetPlacement> placements(allocator_);
    Array<AssetId> assets(allocator_);
    for (const Item& item : entry.items) {
        const AssetPlacement* placement = args_.kinds->Placement(item.type);
        if (placement == nullptr) {
            Log::Warning(LogLevelEditor,
                         "'{Asset}' can no longer be placed in a level; the drop is cancelled",
                         item.name.View());
            return;
        }

        auto pushed =
            placements.TryPushBack({.actor = placement->actor,
                                    .rootField = placement->rootField,
                                    .isActorField = placement->isActorField,
                                    .labelBase = item.name.View(),
                                    .asset = item.asset,
                                    .rotation = LevelDropRotation(place, placement->actor)});
        if (pushed) {
            pushed = assets.TryPushBack(item.asset);
        }

        if (!pushed) {
            Log::Warning(LogLevelEditor, "The dropped assets could not be placed ({Error})",
                         ErrorCodeName(pushed.Error()));
            return;
        }
    }

    const uint64 revision = target.document != nullptr ? target.document->Revision() : 0;
    const CommandResult placed =
        OutlinerActions::PlaceAssetActors(target, revision, placements.View(), place.location,
                                          IsTryoutRunning(), OutlinerActions::DropTitle);
    if (!placed.IsSuccess()) {
        Log::Warning(LogLevelEditor,
                     "The dropped assets could not be placed ({Status}, {Issue}, {Error})",
                     CommandStatusName(placed.status), CommandIssueName(placed.issue),
                     ErrorCodeName(placed.error));
        return;
    }

    if (args_.placed.IsBound()) {
        args_.placed.Execute(assets.View());
    }
}

} // namespace rocks::editor
