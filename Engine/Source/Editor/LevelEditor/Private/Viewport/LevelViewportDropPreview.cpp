#include "LevelViewportDropPreview.h"

#include "../LevelEditorLog.h"
#include "LevelViewportDropLocation.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 두 카메라가 같은 화면을 그리는지다(보기 중심처럼 화면에 닿지 않는 값은 보지 않는다).
bool DropPreviewSameView(const EditorViewportCamera& left,
                         const EditorViewportCamera& right) noexcept {
    return left.type == right.type && left.ViewLocation() == right.ViewLocation() &&
           left.ViewRotation() == right.ViewRotation() && left.fovDegrees == right.fovDegrees &&
           left.orthoZoom == right.orthoZoom;
}

ObjectHandle DropPreviewRootOf(World& world, ObjectHandle actor) noexcept {
    const auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle();
}

} // namespace

LevelViewportDropPreview::LevelViewportDropPreview(Allocator& allocator,
                                                   LevelViewportAssetDropArgs&& args) noexcept
    : allocator_(allocator), args_(Move(args)), sceneSnap_(allocator), items_(allocator),
      entities_(allocator) {
}

bool LevelViewportDropPreview::IsSameDrag(const AssetDragOperation& drag) const noexcept {
    const Span<const AssetDragItem> items = drag.Items();
    // 항목을 옮겨 담지 못했으면 비어 있다. 같은 끌기로 보고 다시 하지 않는다.
    if (failed_ && items_.IsEmpty()) {
        return true;
    }

    if (items.Size() != items_.Size()) {
        return false;
    }

    for (usize index = 0; index < items.Size(); ++index) {
        if (items[index].asset != items_[index].asset || items[index].type != items_[index].type) {
            return false;
        }
    }

    return true;
}

void LevelViewportDropPreview::Follow(const AssetDragOperation& drag, IntVec2 pixel) noexcept {
    if (held_ || (active_ && !IsSameDrag(drag))) {
        End();
    }

    wanted_ = pixel;
    if (active_) {
        return;
    }

    active_ = true;
    for (const AssetDragItem& item : drag.Items()) {
        if (auto pushed = items_.TryPushBack({.asset = item.asset, .type = item.type}); !pushed) {
            Log::Warning(LogLevelEditor, "The dragged assets could not be previewed ({Error})",
                         ErrorCodeName(pushed.Error()));
            items_.Clear();
            failed_ = true;
            return;
        }
    }
}

void LevelViewportDropPreview::Hold() noexcept {
    if (!active_) {
        return;
    }

    held_ = true;
    // 늦게 온 답이 세워 둔 자리를 옮기지 않는다.
    state_ = State::Idle;
}

void LevelViewportDropPreview::End() noexcept {
    Destroy();
    Forget();
}

void LevelViewportDropPreview::Forget() noexcept {
    items_.Clear();
    entities_.Clear();
    state_ = State::Idle;
    answered_ = false;
    active_ = false;
    held_ = false;
    failed_ = false;
}

Result<void> LevelViewportDropPreview::Collect(const EditorViewportCamera& camera, IntVec2 viewSize,
                                               Array<render::EditorPickRequest>& out) noexcept {
    // 앞 프레임에 실렸지만 받아들여지지 않은 것은 새로 묻는다.
    ReleaseLoaded();
    if (!Follows() || state_ != State::Idle) {
        return Result<void>::Success();
    }

    if (answered_ && asked_.pixel == wanted_ && asked_.viewSize == viewSize &&
        DropPreviewSameView(asked_.camera, camera)) {
        return Result<void>::Success();
    }

    render::EditorPickRequest request;
    request.request = nextRequest_;
    request.kind = render::EditorPickKind::Point;
    request.point = wanted_;
    if (auto pushed = out.TryPushBack(request); !pushed) {
        return pushed;
    }

    asked_ = {.request = nextRequest_, .pixel = wanted_, .viewSize = viewSize, .camera = camera};
    ++nextRequest_;
    answered_ = false;
    state_ = State::Loaded;
    return Result<void>::Success();
}

void LevelViewportDropPreview::ReleaseLoaded() noexcept {
    if (state_ == State::Loaded) {
        state_ = State::Idle;
    }
}

void LevelViewportDropPreview::NoteDrawn() noexcept {
    if (state_ == State::Loaded) {
        state_ = State::Sent;
    }
}

bool LevelViewportDropPreview::ApplyResult(const render::EditorPickResult& result) noexcept {
    if (result.request < FirstRequest || result.request >= LevelViewportAssetDrop::FirstRequest) {
        return false;
    }

    // 놓았거나 나간 뒤 온 답, 다시 묻기 전의 답이다.
    if (state_ != State::Sent || result.request != asked_.request) {
        return true;
    }

    state_ = State::Idle;
    answered_ = true;
    // 거부면 닿은 것이 없는 자리다. 놓을 때 같은 까닭이면 그쪽이 Warning을 남긴다.
    const bool hit = result.status != render::EditorPickStatus::Rejected && result.depthValid;
    Place(LevelViewportDropLocation(asked_.camera, asked_.viewSize, asked_.pixel,
                                    hit ? Optional<float>(result.sceneDepth) : Optional<float>()));
    return true;
}

void LevelViewportDropPreview::OnResultLost() noexcept {
    if (state_ == State::Sent) {
        state_ = State::Idle;
    }
}

void LevelViewportDropPreview::Place(const Vec3d& location) noexcept {
    const OutlinerEditTarget target =
        args_.target.IsBound() ? args_.target.Execute() : OutlinerEditTarget{};
    if (!target.IsValid()) {
        return;
    }

    const LevelDropPlace place =
        SnapLevelDrop(*target.world, sceneSnap_, args_.snapping, asked_.camera, asked_.viewSize,
                      asked_.pixel, location);
    const Result<void> placed =
        entities_.IsEmpty() ? Create(target, place) : MoveActors(*target.world, place);
    if (!placed) {
        Log::Warning(LogLevelEditor,
                     "The dragged assets could not be previewed ({Error}); they can still be "
                     "dropped",
                     ErrorCodeName(placed.Error()));
        Destroy();
        failed_ = true;
    }
}

Result<void> LevelViewportDropPreview::Create(const OutlinerEditTarget& target,
                                              const LevelDropPlace& place) noexcept {
    for (const Item& item : items_) {
        if (auto created = CreateOne(target, item, place); !created) {
            return created;
        }
    }

    return Result<void>::Success();
}

Result<void> LevelViewportDropPreview::CreateOne(const OutlinerEditTarget& target, const Item& item,
                                                 const LevelDropPlace& place) noexcept {
    const AssetPlacement* placement =
        args_.kinds != nullptr ? args_.kinds->Placement(item.type) : nullptr;
    if (placement == nullptr) {
        // 끄는 사이 종류를 등록한 모듈이 내려갔다.
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 만든 뒤에는 더하기가 실패하지 않게 자리를 먼저 잡는다.
    if (auto reserved = entities_.TryReserve(entities_.Size() + 1); !reserved) {
        return reserved;
    }

    World& world = *target.world;
    Transform at;
    at.rotation = LevelDropRotation(place, placement->actor);
    at.translation = place.location;
    SpawnParams params = SpawnParams::At(at, target.level);
    params.editorPreview = true;
    auto spawned = world.SpawnActorDeferred(placement->actor, params);
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    const ObjectHandle actor = spawned.Value();
    const auto fail = [&world, actor](ErrorCode error) noexcept {
        (void)world.DestroyActor(actor);
        return Result<void>::Failure(error);
    };
    Guid entity{};
    auto prepared = world.With<Actor>(actor, [&entity](Actor& value) noexcept {
        entity = value.GetEntityGuid();
        return value.SetActorEnableCollision(false);
    });
    if (!prepared) {
        return fail(prepared.Error());
    }

    if (auto finished = world.FinishSpawning(actor); !finished) {
        return fail(finished.Error());
    }

    const ObjectHandle owner = placement->isActorField ? actor : DropPreviewRootOf(world, actor);
    PropertyPathBuffer path;
    if (owner.IsNull()) {
        return fail(ErrorCode::NotFound);
    }

    if (auto parsed =
            ParsePropertyPath(world.Objects(), world.Access(), owner, placement->rootField, path);
        !parsed) {
        return fail(parsed.Error());
    }

    FieldValue value(allocator_);
    value.kind = ValueKind::SoftObjectReference;
    value.guid = item.asset.value;
    if (auto written = PathWrite(world.Objects(), world.Access(), owner, path.View(), value);
        !written) {
        return fail(written.Error());
    }

    (void)entities_.TryPushBack(entity);
    return Result<void>::Success();
}

Result<void> LevelViewportDropPreview::MoveActors(World& world,
                                                  const LevelDropPlace& place) noexcept {
    // entities_는 items_와 같은 차례다(CreateOne이 차례로 더한다).
    for (usize index = 0; index < entities_.Size(); ++index) {
        const ObjectHandle actor = world.FindActorByEntityId(entities_[index]);
        const ObjectHandle root = DropPreviewRootOf(world, actor);
        const AssetPlacement* placement =
            args_.kinds != nullptr ? args_.kinds->Placement(items_[index].type) : nullptr;
        const Quatd rotation =
            placement != nullptr ? LevelDropRotation(place, placement->actor) : Quatd::Identity();
        auto moved = world.With<SceneComponent>(root, [&](SceneComponent& value) noexcept {
            return value.SetWorldLocationAndRotation(place.location, rotation);
        });
        if (!moved) {
            return Result<void>::Failure(moved.Error());
        }
    }

    return Result<void>::Success();
}

void LevelViewportDropPreview::Destroy() noexcept {
    if (entities_.IsEmpty() || !args_.target.IsBound()) {
        return;
    }

    const OutlinerEditTarget target = args_.target.Execute();
    for (const Guid& entity : entities_) {
        const ObjectHandle actor =
            target.IsValid() ? target.world->FindActorByEntityId(entity) : ObjectHandle();
        if (actor.IsNull()) {
            continue;
        }

        if (auto destroyed = target.world->DestroyActor(actor); !destroyed) {
            Log::Warning(LogLevelEditor, "A preview actor could not be removed ({Error})",
                         ErrorCodeName(destroyed.Error()));
        }
    }

    entities_.Clear();
}

} // namespace rocks::editor
