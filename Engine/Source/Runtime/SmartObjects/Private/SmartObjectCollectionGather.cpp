#include "SmartObjectsLog.h"

#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <SmartObjects/SmartObjectCollectionComponent.generated.h>
#include <SmartObjects/SmartObjectCollectionComponent.h>
#include <SmartObjects/SmartObjectComponent.generated.h>
#include <SmartObjects/SmartObjectComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/LevelStrip.h>
#include <World/LevelTransform.h>
#include <World/World.h>

#if ROCKS_WITH_EDITOR_DATA

// 레벨을 저장할 때 모음의 목록을 채운다(Docs/Design/SmartObject 7.4절).
namespace rocks {

namespace {

bool EarlierGuid(const Guid& left, const Guid& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

// 같은 레벨을 다시 저장하면 byte가 같게 하는 순서다.
bool EarlierCollectionEntry(const SmartObjectCollectionEntry& left,
                            const SmartObjectCollectionEntry& right) noexcept {
    if (left.component.entity != right.component.entity) {
        return EarlierGuid(left.component.entity, right.component.entity);
    }

    return StringView::CompareBytes(left.component.subPath.View(), right.component.subPath.View()) <
           0;
}

// Level 하나에서 collection과 월드 층이 같은 컴포넌트를 찾는다.
class SmartObjectGather {
public:
    SmartObjectGather(World& world, ObjectHandle level, ObjectHandle collectionActor,
                      Allocator& allocator) noexcept
        : world_(world), level_(level), collectionActor_(collectionActor), allocator_(allocator),
          actors_(allocator), components_(allocator), entries_(allocator),
          placementActors_(allocator), layers_(allocator), actorLayers_(allocator) {
    }

    Result<void> Run() noexcept {
        auto moved = world_.GetLevelTransform(level_);
        if (!moved) {
            return Result<void>::Failure(moved.Error());
        }

        levelTransform_ = moved.Value();
        auto listed = world_.With<Level>(level_, [&](Level& owner) noexcept -> Result<void> {
            if (auto copied = actors_.TryAppend(owner.Actors()); !copied) {
                return copied;
            }

            // 펼친 prefab의 Actor다.
            return actors_.TryAppend(owner.SpawnedActors());
        });
        if (!listed) {
            return listed;
        }

        for (const ObjectHandle actor : actors_) {
            const LevelPlacementMember member =
                actor.IsNull() ? LevelPlacementMember{} : world_.GetPlacementMember(actor);
            if (member.first) {
                if (auto added = placementActors_.Insert(member.instance, actor); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }
        }

        if (auto read = ReadLayers(collectionActor_, layers_); !read) {
            return read;
        }

        for (const ObjectHandle actor : actors_) {
            if (actor.IsNull()) {
                continue;
            }

            if (auto read = ReadActor(actor); !read) {
                return read;
            }
        }

        algo::Sort(entries_.View(), &EarlierCollectionEntry);
        return Result<void>::Success();
    }

    // 층이 같은 모음 가운데 Actor의 Entity ID가 가장 작은 것이다. 한 Actor에 둘이면 앞의 것이다.
    ObjectHandle FirstCollection() const noexcept {
        return firstCollection_;
    }

    ObjectHandle FirstCollectionActor() const noexcept {
        return firstCollectionActor_;
    }

    Array<SmartObjectCollectionEntry> TakeEntries() noexcept {
        return Move(entries_);
    }

private:
    // actor의 스트리밍이 쓰는 월드 층을 정렬해 겹침 없이 out에 둔다. 배치 하나는 첫 Actor의 층을
    // 쓴다(Docs/Design/WorldStreaming 2.5절).
    Result<void> ReadLayers(ObjectHandle actor, Array<Guid>& out) noexcept {
        out.Clear();
        const LevelPlacementMember member = world_.GetPlacementMember(actor);
        const ObjectHandle* const first =
            member.instance == Guid{} ? nullptr : placementActors_.Find(member.instance);
        auto read = world_.With<Actor>(
            first != nullptr ? *first : actor, [&](const Actor& source) noexcept -> Result<void> {
                for (const SoftObjectRef<Object>& layer : source.WorldLayers()) {
                    if (layer.asset.IsNull() || out.Contains(layer.asset.value)) {
                        continue;
                    }

                    if (auto pushed = out.TryPushBack(layer.asset.value); !pushed) {
                        return pushed;
                    }
                }

                return Result<void>::Success();
            });
        if (read) {
            algo::Sort(out.View(), &EarlierGuid);
        }

        return read;
    }

    // 함께 로드되고 언로드되는지다.
    Result<bool> SharesLayers(ObjectHandle actor) noexcept {
        if (auto read = ReadLayers(actor, actorLayers_); !read) {
            return Result<bool>::Failure(read.Error());
        }

        bool same = actorLayers_.Size() == layers_.Size();
        for (usize index = 0; same && index < layers_.Size(); ++index) {
            same = actorLayers_[index] == layers_[index];
        }

        return Result<bool>::Success(same);
    }

    Result<void> ReadActor(ObjectHandle actor) noexcept {
        const auto editorOnly = IsUnderEditorOnlyClass(world_.Objects(), world_.Access(), actor);
        if (!editorOnly) {
            return Result<void>::Failure(editorOnly.Error());
        }

        if (editorOnly.Value()) {
            return Result<void>::Success();
        }

        const auto count = world_.GetComponents(actor, {});
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        if (auto sized = components_.TryResize(count.Value()); !sized) {
            return sized;
        }

        (void)world_.GetComponents(actor, components_.View());
        for (const ObjectHandle component : components_) {
            if (auto read = ReadComponent(actor, component); !read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadComponent(ObjectHandle actor, ObjectHandle component) noexcept {
        auto type = world_.Objects().AcquireType(world_.Access(), component);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        const bool collection = type.Value().IsA(ObjectTypeIdOf<SmartObjectCollectionComponent>());
        if (!collection && !type.Value().IsA(ObjectTypeIdOf<SmartObjectComponent>())) {
            return Result<void>::Success();
        }

        const auto editorOnly =
            IsUnderEditorOnlyClass(world_.Objects(), world_.Access(), component);
        if (!editorOnly) {
            return Result<void>::Failure(editorOnly.Error());
        }

        if (editorOnly.Value()) {
            return Result<void>::Success();
        }

        const auto shares = SharesLayers(actor);
        if (!shares) {
            return Result<void>::Failure(shares.Error());
        }

        if (!shares.Value()) {
            return Result<void>::Success();
        }

        if (collection) {
            if (firstCollection_.IsNull() ||
                EarlierGuid(world_.GetEntityId(actor), world_.GetEntityId(firstCollectionActor_))) {
                firstCollection_ = component;
                firstCollectionActor_ = actor;
            }

            return Result<void>::Success();
        }

        return world_.With<SmartObjectComponent>(
            component,
            [&](const SmartObjectComponent& source) noexcept { return AddEntry(actor, source); });
    }

    Result<void> AddEntry(ObjectHandle actor, const SmartObjectComponent& source) noexcept {
        if (!source.CanBePartOfCollection() || source.DefinitionAsset().IsNull()) {
            return Result<void>::Success();
        }

        // 컴포넌트도 하위 객체 경로의 정의는 로드하지 않는다.
        if (source.DefinitionAsset().objectPath.ByteCount() != 0) {
            Log::Warning(LogSmartObjects,
                         "The smart object of actor {Owner} is not collected: sub-object paths of "
                         "definition {Asset} are not supported",
                         world_.GetEntityId(actor), source.DefinitionAsset().asset);
            return Result<void>::Success();
        }

        const auto ref = world_.MakeEntityRef(allocator_, source.Handle(), level_);
        if (!ref) {
            return Result<void>::Failure(ref.Error());
        }

        SmartObjectCollectionEntry entry(allocator_);
        if (auto assigned = entry.component.Assign(ref.Value()); !assigned) {
            return assigned;
        }

        if (auto assigned = entry.definitionAsset.TryAssign(source.DefinitionAsset()); !assigned) {
            return assigned;
        }

        if (auto assigned =
                entry.definitionParameters.TryAssign(source.DefinitionParameters(), allocator_);
            !assigned) {
            return assigned;
        }

        entry.transform = RemoveLevelTransformFrom(levelTransform_, source.SmartObjectTransform(),
                                                   LevelTransformParts::All());
        return entries_.TryPushBack(Move(entry));
    }

    World& world_;
    ObjectHandle level_;
    ObjectHandle collectionActor_;
    Allocator& allocator_;
    Transform levelTransform_;
    Array<ObjectHandle> actors_;
    Array<ObjectHandle> components_;
    Array<SmartObjectCollectionEntry> entries_;
    // 배치 인스턴스마다의 첫 Actor다.
    HashMap<Guid, ObjectHandle> placementActors_;
    // 모음의 층과, 지금 보는 Actor의 층이다.
    Array<Guid> layers_;
    Array<Guid> actorLayers_;
    ObjectHandle firstCollection_;
    ObjectHandle firstCollectionActor_;
};

} // namespace

Result<void> SmartObjectCollectionComponent::OnLevelSaving() noexcept {
    World& world = GetWorld();
    const auto level = world.GetActorLevel(GetOwner());
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    SmartObjectGather gather(world, level.Value(), GetOwner(), entries_.GetAllocator());
    if (auto gathered = gather.Run(); !gathered) {
        return gathered;
    }

    const bool first = gather.FirstCollection() == Handle();
    if (!first) {
        Log::Warning(LogSmartObjects,
                     "The smart object collection of actor {Owner} is emptied: actor {First} "
                     "already collects the smart objects of this level and world layers",
                     world.GetEntityId(GetOwner()),
                     world.GetEntityId(gather.FirstCollectionActor()));
    }

    // 등록한 객체와 로드한 정의는 옛 목록의 순서를 따른다. 목록을 바꾸기 전에 놓는다.
    if (active_) {
        ReleaseEntries();
    }

    if (first) {
        entries_ = gather.TakeEntries();
    } else {
        entries_.Clear();
    }

    return active_ ? LoadEntries() : Result<void>::Success();
}

} // namespace rocks

#endif
