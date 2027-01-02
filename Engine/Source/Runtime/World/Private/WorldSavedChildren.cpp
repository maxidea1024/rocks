#include <ContentHashing/DeriveGuid.h>
#include <Core/Guid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Text/String.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <World/WorldSaveSource.h>

// 자식 Actor의 Entity ID와, 자식을 저장 상태 접점에 알리는
// 일이다(Docs/Design/EngineRuntime 47.14절).
namespace rocks {

namespace world_saved_children_cpp {
namespace {

// 형식을 바꾸면 버전을 올린다. 저장 게임이 이 값으로 자식을 찾는다.
constexpr StringView ChildActorEntityDomain = "Rocks.World.ChildActorEntity.v1";

Guid DeriveChildEntity(const Guid& parent, StringView path) noexcept {
    const GuidByteArray source = GuidBytes(parent);
    const Span<const uint8> parts[] = {
        source.View(),
        Span<const uint8>(reinterpret_cast<const uint8*>(path.Data()), path.ByteCount())};
    return DeriveGuid(ChildActorEntityDomain, parts);
}

} // namespace
} // namespace world_saved_children_cpp

Result<World::ChildActorPlace> World::PlaceChildActor(ObjectHandle owner,
                                                      ObjectHandle component) noexcept {
    using Out = Result<ChildActorPlace>;
    ChildActorPlace place;
    place.owner = owner;
    const ActorRecord* parent = FindActorRecord(owner);
    if (parent == nullptr) {
        return Out::Failure(ErrorCode::StaleHandle);
    }

    // 다시 찾을 수 없는 자식의 자손도 다시 찾을 수 없다.
    if (!parent->parentComponent.IsNull() && !parent->derivedChild) {
        return Out::Success(place);
    }

    // 실행 중에 붙인 컴포넌트의 이름은 붙인 차례에 달려 있어, 다음에는 다른 것을 가리킨다.
    auto origin = objects_.GetOrigin(Access(), component);
    if (!origin) {
        return Out::Failure(origin.Error());
    }

    if (origin.Value() == ObjectOrigin::Runtime) {
        return Out::Success(place);
    }

    String path(allocator_);
    if (auto named = objects_.GetObjectPath(Access(), component, path); !named) {
        return Out::Failure(named.Error());
    }

    if (path.IsEmpty()) {
        return Out::Success(place);
    }

    const Guid entity = world_saved_children_cpp::DeriveChildEntity(parent->entityId, path.View());
    if (entityIndex_.Contains(entity)) {
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "The child actor of {Component} in actor {Actor} is not saved, because "
                     "another actor already uses its entity ID {Entity}",
                     path.View(), parent->entityId, entity);
        return Out::Success(place);
    }

    place.entity = entity;
    return Out::Success(place);
}

SavedChildActor World::DescribeSavedChild(ObjectHandle child, TypeId type,
                                          const ChildActorPlace& place) const noexcept {
    SavedChildActor described;
    described.actor = child;
    described.entity = place.entity;
    described.type = type;
    described.parent = GetEntityId(place.owner);
    ObjectHandle root = place.owner;
    for (ObjectHandle above = ParentActorOf(root); !above.IsNull(); above = ParentActorOf(root)) {
        root = above;
    }

    described.root = GetEntityId(root);
    described.rootFromLevel = IsActorFromLevel(root);
    return described;
}

void World::AnnounceSavedChild(ObjectHandle child, TypeId type,
                               const ChildActorPlace& place) noexcept {
    if (place.entity == Guid{}) {
        return;
    }

    FindActorRecord(child)->derivedChild = true;
    if (saveSource_ != nullptr) {
        saveSource_->OnChildActorArriving(*this, DescribeSavedChild(child, type, place));
    }
}

void World::EndSavedChild(const ActorRecord& record) noexcept {
    // 받은 자식의 상태는 서버가 저장한다.
    if (record.derivedChild && !record.receivedChild && saveSource_ != nullptr && !HasEndedPlay() &&
        FindOpenRegenerationSlot(record.entityId) == Array<RegenerationSlot>::NotFound) {
        bool failed = false;
        for (const ActorRecord* above = &record; above != nullptr;
             above = FindActorRecord(ParentActorOf(above->handle))) {
            failed = failed || above->failed || above->rolledBack ||
                     DidComponentFail(above->parentComponent);
        }

        saveSource_->OnChildActorEnded(record.entityId, failed);
    }
}

void World::ReleaseChildIdentities(Span<const ObjectHandle> children) noexcept {
    for (const ObjectHandle child : children) {
        ActorRecord* record = FindActorRecord(child);
        // 파괴를 바로 요청한 Actor는 그때 놓았다.
        if (record == nullptr || record->state == ActorState::PendingDestroy) {
            continue;
        }

        EndSavedChild(*record);
        ForgetEntityId(*record);
        // 미룬 파괴를 적용할 때 새 자식의 기록을 지우지 않게 한다.
        record->derivedChild = false;
    }
}

void World::ReissueChildIdentity(ObjectHandle child) noexcept {
    ActorRecord* record = FindActorRecord(child);
    // 자리에서 구한 ID가 아니면 다른 Actor와 겹치지 않는다.
    if (record == nullptr || !record->derivedChild || record->state == ActorState::PendingDestroy) {
        return;
    }

    ReleaseChildIdentities(Span<const ObjectHandle>(&child, 1));
    auto fresh = TryNewGuid();
    const bool issued =
        fresh && entityIndex_.Reserve(entityIndex_.Count() + 1) &&
        With<Actor>(child, [&fresh](Actor& value) noexcept { value.entityGuid_ = fresh.Value(); });
    if (!issued) {
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "Actor #{Actor} could not get a new entity ID after it was separated from its "
                     "parent; it cannot be found by entity ID",
                     child.slot);
        return;
    }

    record->entityId = fresh.Value();
    (void)entityIndex_.Insert(record->entityId, child);
}

} // namespace rocks
