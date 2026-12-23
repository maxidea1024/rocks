#include "LevelEmbeddedLevels.h"

#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

#include "LevelEntityOrder.h"

// 스트리밍 레벨에 굽는 안쪽 레벨 찾기다(Docs/Design/WorldStreaming 3.8절 7).
namespace rocks::level_detail {

namespace embedded_levels {

constexpr LogCategory LogEmbeddedLevels{"LevelAssets"};

bool EntryLess(const AssetIndexEntry* left, const AssetIndexEntry* right) noexcept {
    return level_entity_order::Less(left->id.value, right->id.value);
}

bool IsStreamingEntry(const AssetIndexEntry& entry) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() == LevelStreamingTagKey) {
            return true;
        }
    }

    return false;
}

// 닫힘을 모으는 상태다.
struct Closure {
    explicit Closure(Allocator& allocator) noexcept : seen(allocator) {
    }

    const AssetIndex* index = nullptr;
    HashSet<AssetId, SeededHash<AssetId>> seen;
    Array<const AssetIndexEntry*>* out = nullptr;
};

// entry의 태그가 가리키는 레벨 가운데 처음 만난 것을 더한다.
Result<void> AddTagged(Closure& closure, const AssetIndexEntry& entry) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() != LevelEmbeddedLevelTagKey) {
            continue;
        }

        auto id = AssetId::TryParse(tag.value.View());
        if (!id) {
            Log::Error(LogEmbeddedLevels,
                       "Level {Level} has an index tag that does not name an embedded level "
                       "({Value}); save the level again",
                       entry.id.value, tag.value.View());
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (closure.seen.Contains(id.Value())) {
            continue;
        }

        auto found = closure.index->FindById(id.Value());
        if (!found) {
            Log::Error(LogEmbeddedLevels,
                       "Level {Level} embeds level {Embedded}, which cannot be found in the asset "
                       "index ({Error}); restore that level, or change the level instance and save",
                       entry.id.value, id.Value().value, ErrorCodeName(found.Error()));
            return Result<void>::Failure(found.Error());
        }

        if (auto added = closure.seen.Add(id.Value()); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto pushed = closure.out->TryPushBack(found.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool InstancedLess(const InstancedLevel& left, const InstancedLevel& right) noexcept {
    return level_entity_order::Less(left.id.value, right.id.value);
}

// entry의 두 태그가 가리키는 레벨 가운데 처음 만난 것을 더한다.
Result<void> AddInstanced(const AssetIndex& index, const AssetIndexEntry& entry,
                          HashSet<AssetId, SeededHash<AssetId>>& seen,
                          Array<InstancedLevel>& out) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() != LevelEmbeddedLevelTagKey &&
            tag.key.View() != LevelStandaloneLevelTagKey) {
            continue;
        }

        auto id = AssetId::TryParse(tag.value.View());
        if (!id) {
            Log::Error(LogEmbeddedLevels,
                       "Level {Level} has an index tag that does not name a level of its level "
                       "instances ({Value}); save the level again",
                       entry.id.value, tag.value.View());
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (seen.Contains(id.Value())) {
            continue;
        }

        auto found = index.FindById(id.Value());
        if (!found && found.Error() != ErrorCode::NotFound) {
            Log::Error(LogEmbeddedLevels,
                       "Level {Level} has a level instance of level {Inner}, which cannot be read "
                       "from the asset index ({Error})",
                       entry.id.value, id.Value().value, ErrorCodeName(found.Error()));
            return Result<void>::Failure(found.Error());
        }

        if (auto added = seen.Add(id.Value()); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto pushed =
                out.TryPushBack(InstancedLevel{id.Value(), found ? found.Value() : nullptr});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace embedded_levels

bool LevelInstanceRowLess(const LevelInstanceRow& left, const LevelInstanceRow& right) noexcept {
    return level_entity_order::Less(left.entity, right.entity);
}

bool StandaloneLevelRowLess(const LevelInstanceRow& left, const LevelInstanceRow& right) noexcept {
    if (!(left.entity == right.entity)) {
        return level_entity_order::Less(left.entity, right.entity);
    }

    if (!(left.level == right.level)) {
        return level_entity_order::Less(left.level.value, right.level.value);
    }

    // 위치 3개, 회전 4개, 배율 3개다.
    constexpr usize TransformValues = 10;
    const auto values = [](const Transform& at) noexcept {
        struct Values {
            double data[TransformValues];
        };
        return Values{{at.translation.x, at.translation.y, at.translation.z, at.rotation.x,
                       at.rotation.y, at.rotation.z, at.rotation.w, at.scale.x, at.scale.y,
                       at.scale.z}};
    };
    const auto first = values(left.transform);
    const auto second = values(right.transform);
    for (usize index = 0; index < TransformValues; ++index) {
        if (first.data[index] != second.data[index]) {
            return first.data[index] < second.data[index];
        }
    }

    return false;
}

Result<LevelInstanceValue> LevelInstanceOf(ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           ObjectHandle actor) noexcept {
    using Out = Result<LevelInstanceValue>;
    {
        auto type = registry.AcquireType(access, actor);
        if (!type) {
            return Out::Failure(type.Error());
        }

        if (!type.Value().IsA(ObjectTypeIdOf<LevelInstanceActor>())) {
            return Out::Success(LevelInstanceValue{});
        }
    }

    auto borrowed = registry.Resolve<LevelInstanceActor>(access, actor);
    if (!borrowed) {
        return Out::Failure(borrowed.Error());
    }

    auto instance = borrowed.Value().Get();
    if (!instance) {
        return Out::Failure(instance.Error());
    }

    return Out::Success(
        LevelInstanceValue{instance.Value()->level.asset, instance.Value()->runtimeBehavior});
}

Result<AssetId> EmbeddedLevelOf(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle actor) noexcept {
    auto instance = LevelInstanceOf(registry, access, actor);
    if (!instance) {
        return Result<AssetId>::Failure(instance.Error());
    }

    return Result<AssetId>::Success(
        instance.Value().behavior == LevelInstanceRuntimeBehavior::Embedded ? instance.Value().level
                                                                            : AssetId{});
}

Result<LevelInstanceRow>
FindUnsavedLevelInstance(ObjectRegistry& registry, const ObjectAccessContext& access,
                         Span<const ObjectHandle> actors, Span<const LevelInstanceRow> embedded,
                         Span<const LevelInstanceRow> standalone) noexcept {
    using Out = Result<LevelInstanceRow>;
    for (const ObjectHandle actor : actors) {
        if (actor.IsNull()) {
            continue;
        }

        auto instance = LevelInstanceOf(registry, access, actor);
        if (!instance) {
            return Out::Failure(instance.Error());
        }

        if (instance.Value().level.IsNull()) {
            continue;
        }

        // 레벨과 자리가 비어 있어 그 entity의 첫 행보다 뒤가 아니다.
        LevelInstanceRow key;
        {
            auto borrowed = registry.Resolve<Actor>(access, actor);
            if (!borrowed) {
                return Out::Failure(borrowed.Error());
            }

            auto value = borrowed.Value().Get();
            if (!value) {
                return Out::Failure(value.Error());
            }

            key.entity = value.Value()->GetEntityGuid();
        }

        const Span<const LevelInstanceRow> rows =
            instance.Value().behavior == LevelInstanceRuntimeBehavior::Embedded ? embedded
                                                                                : standalone;
        const usize row = algo::LowerBound(rows, key, &StandaloneLevelRowLess);
        if (row >= rows.Size() || !(rows[row].entity == key.entity) ||
            !(rows[row].level == instance.Value().level)) {
            key.level = instance.Value().level;
            return Out::Success(key);
        }
    }

    return Out::Success(LevelInstanceRow{});
}

Result<void> CollectInstancedLevels(Allocator& allocator, const AssetIndexEntry& entry,
                                    const AssetIndex& index, Array<InstancedLevel>& out) noexcept {
    out.Clear();
    if (!embedded_levels::IsStreamingEntry(entry)) {
        return Result<void>::Success();
    }

    HashSet<AssetId, SeededHash<AssetId>> seen(allocator);
    if (auto added = seen.Add(entry.id); !added) {
        return Result<void>::Failure(added.Error());
    }

    if (auto tagged = embedded_levels::AddInstanced(index, entry, seen, out); !tagged) {
        return tagged;
    }

    for (usize at = 0; at < out.Size(); ++at) {
        const AssetIndexEntry* level = out[at].entry;
        if (level == nullptr) {
            continue;
        }

        if (auto tagged = embedded_levels::AddInstanced(index, *level, seen, out); !tagged) {
            return tagged;
        }
    }

    algo::Sort(out.View(), &embedded_levels::InstancedLess);
    return Result<void>::Success();
}

Result<void> CollectEmbeddedLevels(Allocator& allocator, const AssetIndexEntry& entry,
                                   const AssetIndex& index,
                                   Array<const AssetIndexEntry*>& out) noexcept {
    out.Clear();
    if (!embedded_levels::IsStreamingEntry(entry)) {
        return Result<void>::Success();
    }

    embedded_levels::Closure closure(allocator);
    closure.index = &index;
    closure.out = &out;
    if (auto added = closure.seen.Add(entry.id); !added) {
        return Result<void>::Failure(added.Error());
    }

    if (auto tagged = embedded_levels::AddTagged(closure, entry); !tagged) {
        return tagged;
    }

    // 더하면서 넓이 우선으로 내려간다. 배열이 다시 할당될 수 있어 항목 포인터를 먼저 꺼낸다.
    for (usize at = 0; at < out.Size(); ++at) {
        const AssetIndexEntry* level = out[at];
        if (auto tagged = embedded_levels::AddTagged(closure, *level); !tagged) {
            return tagged;
        }
    }

    algo::Sort(out.View(), &embedded_levels::EntryLess);
    return Result<void>::Success();
}

} // namespace rocks::level_detail
