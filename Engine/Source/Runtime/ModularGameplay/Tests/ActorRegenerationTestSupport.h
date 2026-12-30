#pragma once

#include "ActorExtensionTestSupport.h"

#include <World/ActorRegeneration.h>

// 타입을 다시 읽어 Actor와 컴포넌트가 새 객체가 되는 일을 시험에서 흉내 낸다. 스크립트 다시 읽기가
// World에 하는 순서를 그대로 부른다.
namespace rocks::test::actor_extension {

struct HandleMoves {
    ObjectHandle from[2];
    ObjectHandle to[2];
};

// 끝낸 옛 Actor의 재생성 자리를 놓는다. 스크립트 다시 읽기는 묶음 끝에 성공과 실패를 가리지 않고
// 놓는다.
struct RegenerationSlot {
    RegenerationSlot(World& owner, ObjectHandle ended) noexcept : world(owner), actor(ended) {
    }

    ~RegenerationSlot() {
        world.ReleaseRegenerationSlot(actor);
    }

    RegenerationSlot(const RegenerationSlot&) = delete;
    RegenerationSlot& operator=(const RegenerationSlot&) = delete;

    World& world;
    ObjectHandle actor;
};

inline ObjectHandle RemapMoves(void* user, ObjectHandle old) noexcept {
    const auto& moves = *static_cast<const HandleMoves*>(user);
    for (uint32 index = 0; index < 2; ++index) {
        if (old == moves.from[index] && !old.IsNull()) {
            return moves.to[index];
        }
    }

    return old;
}

// actor와 그 part를 새 객체로 바꾼다. actor의 다른 컴포넌트는 만들지 못한 것이 된다. meanwhile은 옛
// 객체가 끝나고 새 객체가 생기기 전에 부른다.
template <class Callable>
Result<ObjectHandle> Regenerate(World& world, Allocator& allocator, ObjectHandle old,
                                ObjectHandle oldPart, Callable&& meanwhile) noexcept {
    using Output = Result<ObjectHandle>;
    ActorRegenerationRecord record(allocator);
    ComponentRegenerationRecord partRecord(allocator);
    if (auto captured = world.CaptureActorRegeneration(old, record); !captured) {
        return Output::Failure(captured.Error());
    }

    if (auto captured = world.CaptureComponentRegeneration(oldPart, partRecord); !captured) {
        return Output::Failure(captured.Error());
    }

    const ObjectHandle ended[] = {old};
    if (auto end = world.EndActorsForRegeneration(Span<const ObjectHandle>(ended, 1)); !end) {
        return Output::Failure(end.Error());
    }

    const RegenerationSlot slot(world, old);
    meanwhile();
    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    if (!fresh) {
        return fresh;
    }

    auto freshPart = world.AddComponentForRegeneration(fresh.Value(), partRecord.type, partRecord);
    if (!freshPart) {
        return freshPart;
    }

    HandleMoves moves{{old, oldPart}, {fresh.Value(), freshPart.Value()}};
    CHECK(world.RestoreActorRegeneration(fresh.Value(), record, &RemapMoves, &moves).IsOk());
    CHECK(world.RestoreComponentRegeneration(freshPart.Value(), partRecord, &RemapMoves, &moves)
              .IsOk());
    CHECK(world.RemapRegeneratedHandles(&RemapMoves, &moves).IsOk());
    if (auto finished = world.FinishSpawning(fresh.Value()); !finished) {
        return Output::Failure(finished.Error());
    }

    return fresh;
}

template <class Callable>
Result<ObjectHandle> Regenerate(ExtensionGame& game, ObjectHandle old, ObjectHandle oldPart,
                                Callable&& meanwhile) noexcept {
    return Regenerate(game.Current(), game.allocator, old, oldPart, meanwhile);
}

} // namespace rocks::test::actor_extension
