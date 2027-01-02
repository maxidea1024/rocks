#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ActorLabelSet.h"

#include "ActorLabelText.h"
#include "PlacedPrefabLookup.h"

#include <Core/Math/MathUtility.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabSpawn.h>

namespace rocks::editor::detail {

Result<void> ActorLabelSet::Add(StringView name) noexcept {
    String copy(allocator_);
    if (auto assigned = copy.TryAssign(name); !assigned) {
        return assigned;
    }

    auto added = names_.Add(Move(copy));
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<void> ActorLabelSet::Collect(World& world) noexcept {
    Result<void> collected = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (collected && !world.IsPendingDestroy(actor)) {
            collected = VisitShownActorLabel(
                world, actor, [this](StringView name) noexcept { return Add(name); });
        }
    });
    const PlacedPrefabServices services = FindPlacedPrefabServices(world);
    if (!collected || !services.IsValid()) {
        return collected;
    }

    Array<PrefabInstanceId> instances(allocator_);
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        if (collected) {
            collected = services.prefabs->CollectInstances(level, instances);
        }
    });
    for (usize index = 0; index < instances.Size() && collected; ++index) {
        const PrefabInstanceRecord* record = services.prefabs->FindInstance(instances[index]);
        if (record != nullptr && !record->label.IsEmpty()) {
            collected = Add(record->label.View());
        }
    }

    return collected;
}

Result<uint64> ActorLabelSet::FindFree(StringView prefix, uint64 start,
                                       String& out) const noexcept {
    uint64 number = start + 1;
    if (const ActorLabelRun* run = runs_.Find(prefix);
        run != nullptr && number >= run->first && number < run->end) {
        number = run->end;
    }

    for (;; ++number) {
        if (auto formatted = FormatActorLabel(prefix, number, out); !formatted) {
            return Result<uint64>::Failure(formatted.Error());
        }

        if (!names_.Contains(out.View())) {
            return Result<uint64>::Success(number);
        }
    }
}

Result<void> ActorLabelSet::NoteRun(StringView prefix, uint64 start, uint64 taken) noexcept {
    ActorLabelRun made{start + 1, taken + 1};
    if (ActorLabelRun* run = runs_.Find(prefix); run != nullptr) {
        // 이어지거나 겹치면 합친다. 떨어진 구간은 새것만 둔다(잊어도 다시 훑을 뿐이다).
        if (made.first <= run->end && run->first <= made.end) {
            made.first = math::Min(made.first, run->first);
            made.end = math::Max(made.end, run->end);
        }

        *run = made;
        return Result<void>::Success();
    }

    String key(allocator_);
    if (auto assigned = key.TryAssign(prefix); !assigned) {
        return assigned;
    }

    auto added = runs_.Insert(Move(key), made);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<void> ActorLabelSet::MakeUnique(StringView base, String& out) noexcept {
    out.Clear();
    if (base.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView whole = CutActorLabel(base, Actor::MaxLabelBytes);
    Result<void> made = Result<void>::Success();
    if (!names_.Contains(whole)) {
        made = out.TryAssign(whole);
    } else {
        ActorLabelParts parts = SplitActorLabel(whole);
        for (;;) {
            auto number = FindFree(parts.prefix, parts.index, out);
            if (!number) {
                made = Result<void>::Failure(number.Error());
                break;
            }

            const usize bytes = out.View().ByteCount();
            if (bytes <= Actor::MaxLabelBytes) {
                made = NoteRun(parts.prefix, parts.index, number.Value());
                break;
            }

            // 숫자 자리만큼 앞부분을 줄이고 다시 찾는다(앞부분이 늘 짧아지므로 끝난다).
            const usize digits = bytes - parts.prefix.ByteCount();
            parts.prefix = CutActorLabel(parts.prefix, Actor::MaxLabelBytes - digits);
        }
    }

    if (made) {
        made = Add(out.View());
    }

    if (!made) {
        out.Clear();
    }

    return made;
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
