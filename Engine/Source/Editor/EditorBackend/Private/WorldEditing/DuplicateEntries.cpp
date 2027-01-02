#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "DuplicateEntries.h"

#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

constexpr uint32 NoDuplicateOwner = NumericLimits<uint32>::Max();

StringView DuplicateRefusalText(ActorDuplicateRefusal refusal) noexcept {
    switch (refusal) {
    case ActorDuplicateRefusal::ClassRefuses:
        return "its class does not allow it";
    case ActorDuplicateRefusal::PrefabInstance:
        return "it belongs to a prefab instance";
    case ActorDuplicateRefusal::Transient:
        return "it is not saved with the level";
    case ActorDuplicateRefusal::None:
        break;
    }

    return "";
}

// 모으는 동안의 상태다. owners와 refused는 entries와 나란하다.
struct DuplicateGathering {
    explicit DuplicateGathering(Allocator& allocator) noexcept
        : places(allocator), owners(allocator), refused(allocator) {
    }

    HashMap<ObjectHandle, uint32> places;
    // 이 Actor를 일부로 가진 항목의 색인이다.
    Array<uint32> owners;
    // 클래스가 거부했는지다(일부면 받는다).
    Array<uint8> refused;
};

Result<void> AddDuplicateEntry(DuplicateGathering& state, Array<DuplicateEntry>& out,
                               ObjectHandle actor, uint32 owner) noexcept {
    const uint32 place = static_cast<uint32>(out.Size());
    if (auto added = state.places.Insert(actor, place); !added) {
        return Result<void>::Failure(added.Error());
    }

    if (auto pushed = state.owners.TryPushBack(owner); !pushed) {
        return pushed;
    }

    if (auto pushed = state.refused.TryPushBack(0); !pushed) {
        return pushed;
    }

    DuplicateEntry entry;
    entry.actor = actor;
    return out.TryPushBack(entry);
}

Result<void> CheckDuplicateEntry(World& world, DuplicateGathering& state,
                                 const Array<DuplicateEntry>& out, usize index) noexcept {
    const ObjectHandle actor = out[index].actor;
    // 고른 인스턴스는 부르는 쪽이 이미 갈랐다. 일부로 든 것은 인스턴스에서 떼어 복제할 수 없다.
    auto refusal =
        IsPlacedPrefabObject(world, actor)
            ? Result<ActorDuplicateRefusal>::Success(ActorDuplicateRefusal::PrefabInstance)
            : CheckActorDuplicate(world, actor);
    if (!refusal) {
        if (state.owners[index] != NoDuplicateOwner) {
            Log::Warning(LogEditorBackend,
                         "Actor #{Slot} cannot be duplicated: its part, actor #{Part}, is not a "
                         "live actor of this world ({Error})",
                         out[state.owners[index]].actor.slot, actor.slot,
                         ErrorCodeName(refusal.Error()));
        }

        return Result<void>::Failure(refusal.Error());
    }

    if (refusal.Value() == ActorDuplicateRefusal::ClassRefuses) {
        // 뒤 항목의 일부일 수 있으므로 다 모은 뒤 정한다.
        state.refused[index] = 1;
        return Result<void>::Success();
    }

    if (refusal.Value() != ActorDuplicateRefusal::None) {
        if (state.owners[index] == NoDuplicateOwner) {
            Log::Warning(LogEditorBackend, "Actor #{Slot} cannot be duplicated: {Reason}",
                         actor.slot, DuplicateRefusalText(refusal.Value()));
        } else {
            Log::Warning(LogEditorBackend,
                         "Actor #{Slot} cannot be duplicated because its part, actor #{Part}, "
                         "cannot: {Reason}",
                         out[state.owners[index]].actor.slot, actor.slot,
                         DuplicateRefusalText(refusal.Value()));
        }

        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

// parts를 owner의 일부로 더한다.
Result<void> AddDuplicateParts(DuplicateGathering& state, Array<DuplicateEntry>& out,
                               Span<const ObjectHandle> parts, uint32 owner) noexcept {
    for (const ObjectHandle part : parts) {
        const uint32* place = state.places.Find(part);
        if (place == nullptr) {
            if (auto added = AddDuplicateEntry(state, out, part, owner); !added) {
                return added;
            }

            continue;
        }

        if (state.owners[*place] == owner) {
            Log::Warning(LogEditorBackend,
                         "Actor #{Slot} lists its part, actor #{Part}, twice; no actor is "
                         "duplicated",
                         out[owner].actor.slot, part.slot);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (state.owners[*place] != NoDuplicateOwner) {
            Log::Warning(LogEditorBackend,
                         "Actor #{Slot} is a part of both actor #{First} and actor #{Second}; no "
                         "actor is duplicated",
                         part.slot, out[state.owners[*place]].actor.slot, out[owner].actor.slot);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        state.owners[*place] = owner;
    }

    return Result<void>::Success();
}

// 묶음의 번호를 정하고, 클래스가 거부한 것이 일부로만 들었는지 본다.
Result<void> FinishDuplicateEntries(const DuplicateGathering& state,
                                    Array<DuplicateEntry>& out) noexcept {
    for (usize index = 0; index < out.Size(); ++index) {
        if (state.refused[index] != 0 && state.owners[index] == NoDuplicateOwner) {
            Log::Warning(LogEditorBackend, "Actor #{Slot} cannot be duplicated: {Reason}",
                         out[index].actor.slot,
                         DuplicateRefusalText(ActorDuplicateRefusal::ClassRefuses));
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        uint32 root = static_cast<uint32>(index);
        usize steps = 0;
        while (state.owners[root] != NoDuplicateOwner) {
            root = state.owners[root];
            if (++steps > out.Size()) {
                Log::Warning(LogEditorBackend,
                             "Actor #{Slot} is a part of itself; no actor is duplicated",
                             out[index].actor.slot);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        out[index].root = root;
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CollectDuplicateEntries(Allocator& allocator, World& world,
                                     Span<const ObjectHandle> sources,
                                     Array<DuplicateEntry>& out) noexcept {
    out.Clear();
    DuplicateGathering state(allocator);
    if (auto reserved = out.TryReserve(sources.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle source : sources) {
        if (state.places.Contains(source)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = AddDuplicateEntry(state, out, source, NoDuplicateOwner); !added) {
            return added;
        }
    }

    // 도는 동안 뒤에 일부가 늘어난다.
    Array<ObjectHandle> parts(allocator);
    for (usize index = 0; index < out.Size(); ++index) {
        if (auto checked = CheckDuplicateEntry(world, state, out, index); !checked) {
            return checked;
        }

        parts.Clear();
        auto collected = world.With<Actor>(out[index].actor, [&](Actor& actor) noexcept {
            return actor.AppendDuplicateParts(parts);
        });
        if (!collected) {
            Log::Warning(LogEditorBackend,
                         "Actor #{Slot} cannot be duplicated: its parts could not be listed "
                         "({Error})",
                         out[index].actor.slot, ErrorCodeName(collected.Error()));
            return collected;
        }

        if (auto added = AddDuplicateParts(state, out, parts.View(), static_cast<uint32>(index));
            !added) {
            return added;
        }
    }

    return FinishDuplicateEntries(state, out);
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
