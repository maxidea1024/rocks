#include "LevelStreamingDescriptors.h"

#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Vector3.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/StreamingActorDescriptor.generated.h>
#include <LevelAssets/WorldLayerAsset.generated.h>
#include <LevelAssets/WorldLayerAsset.h>
#include <LevelAssetsEditor/AssetBoundsReader.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/NameField.h>
#include <Object/ObjectAccessContext.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/Actor.generated.h>
#include <World/ActorReferences.h>
#include <World/EntityRemap.h>
#include <World/Level.generated.h>
#include <World/LevelScript.generated.h>
#include <World/LevelStrip.h>
#include <World/LevelTransform.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

#include "LevelEmbeddedLevels.h"
#include "LevelEntityOrder.h"

// 레벨 저장의 스트리밍 기술자 만들기다(Docs/Design/WorldStreaming 2.5절).
namespace rocks::level_detail {

namespace level_streaming {

constexpr LogCategory LogLevelStreaming{"LevelAssets"};

bool GuidOrder(const Guid& left, const Guid& right) noexcept {
    return level_entity_order::Less(left, right);
}

bool AssetOrder(const AssetId& left, const AssetId& right) noexcept {
    return level_entity_order::Less(left.value, right.value);
}

// 정렬한 values에서 겹치는 값을 뺀다.
template <class T>
Result<void> SortUnique(Array<T>& values, bool (*less)(const T&, const T&) noexcept) noexcept {
    algo::Sort(values.View(), less);
    usize kept = 0;
    for (usize index = 0; index < values.Size(); ++index) {
        if (kept == 0 || !(values[kept - 1] == values[index])) {
            values[kept] = values[index];
            ++kept;
        }
    }

    return values.TryResize(kept);
}

// 레벨 좌표 상자다. 빈 상자는 아무것도 담지 않는다.
struct LevelBox {
    Vec3d min{};
    Vec3d max{};
    bool filled = false;

    void Add(const Vec3d& low, const Vec3d& high) noexcept {
        if (!filled) {
            min = low;
            max = high;
            filled = true;
            return;
        }

        min = ComponentMin(min, low);
        max = ComponentMax(max, high);
    }
};

// Actor 하나에서 읽은 저장 값이다.
struct ActorFacts {
    explicit ActorFacts(Allocator& allocator) noexcept : components(allocator), layers(allocator) {
    }

    Guid entity;
    Name grid;
    bool spatial = true;
    ObjectHandle root;
    Array<ObjectHandle> components;
    Array<AssetId> layers;
};

// 저장 하나의 기술자를 만든다.
class DescriptorBuilder {
public:
    DescriptorBuilder(Allocator& allocator, World& world, ObjectHandle level, AssetId asset,
                      const AssetTypeHookTable* hooks, AssetBoundsReader& assetBounds,
                      LevelStreamingDraft& out) noexcept
        : allocator_(allocator), world_(world), registry_(world.Objects()), access_(world.Access()),
          level_(level), asset_(asset), hooks_(hooks), assetBounds_(assetBounds), out_(out),
          actors_(allocator), spawned_(allocator), targets_(allocator), rowActors_(allocator),
          actorRows_(allocator), placementRows_(allocator), boxes_(allocator) {
    }

    Result<void> Build() noexcept {
        // 월드 좌표 bounds를 레벨 좌표로 옮길 기준이다(보통 항등 — 옮겨 놓은 하위 레벨만 다르다).
        auto moved = world_.GetLevelTransform(level_);
        if (!moved) {
            return Result<void>::Failure(moved.Error());
        }

        levelTransform_ = moved.Value();
        levelMoved_ = !IsIdentityLevelTransform(levelTransform_);
        if (auto read = ReadLevel(); !read) {
            return read;
        }

        for (const ObjectHandle actor : actors_) {
            if (auto added = AddActorRow(actor); !added) {
                return added;
            }
        }

        for (const ObjectHandle actor : spawned_) {
            if (auto merged = MergeExpandedActor(actor); !merged) {
                return merged;
            }
        }

        // 행이 모두 있어야 참조 대상을 행으로 바꿀 수 있다.
        for (const RowActor& entry : rowActors_) {
            if (auto referenced = AddReferences(entry); !referenced) {
                return referenced;
            }
        }

        return Finish();
    }

private:
    // 행에 참조를 더하는 Actor다(저장 Actor 또는 펼친 Actor).
    struct RowActor {
        ObjectHandle actor;
        uint32 row = 0;
    };

    Result<void> ReadLevel() noexcept {
        Array<TypeId> missingHooks(allocator_);
        auto read = world_.With<Level>(level_, [&](Level& owner) noexcept -> Result<void> {
            if (auto copied = actors_.TryAppend(owner.Actors()); !copied) {
                return copied;
            }

            if (auto copied = spawned_.TryAppend(owner.SpawnedActors()); !copied) {
                return copied;
            }

            for (const InstancedStruct<>& element : owner.Placements()) {
                if (element.IsEmpty()) {
                    continue;
                }

                if (auto added = AddPlacementRow(element, missingHooks); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
        if (!read) {
            return read;
        }

        // 스트리밍 여부는 저장 검증이 있음을 보장한 WorldSettings(actors 0번)에서 읽는다.
        if (actors_.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return world_.With<WorldSettings>(
            actors_[0], [&](WorldSettings& settings) noexcept -> Result<void> {
                out_.enabled = settings.streaming.enabled;
                for (const WorldLayerEntry& entry : settings.streaming.layers) {
                    if (entry.layer.asset.IsNull()) {
                        continue;
                    }

                    if (auto pushed = out_.layers.TryPushBack(entry.layer.asset); !pushed) {
                        return pushed;
                    }
                }

                return Result<void>::Success();
            });
    }

    // 새 행을 만들고 그 번호를 돌려준다.
    Result<uint32> AddRow(StreamingDescriptorKind kind, const Guid& entity,
                          const Guid& type) noexcept {
        StreamingActorDescriptor row(allocator_);
        row.kind = kind;
        row.entity = entity;
        row.type = type;
        const uint32 index = static_cast<uint32>(out_.descriptors.Size());
        if (!out_.descriptors.TryPushBack(Move(row)) || !boxes_.TryPushBack(LevelBox{})) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<uint32>::Success(index);
    }

    Result<void> AddPlacementRow(const InstancedStruct<>& element,
                                 Array<TypeId>& missingHooks) noexcept {
        const TypeId type = element.Type().Id();
        const auto* hook = hooks_ != nullptr
                               ? static_cast<const EntityRemapPlacementHook*>(
                                     hooks_->FindExtension(type, LevelPlacementRemapExtension))
                               : nullptr;
        if (hook == nullptr || hook->instance == nullptr) {
            for (const TypeId& known : missingHooks) {
                if (known == type) {
                    return Result<void>::Success();
                }
            }

            Log::Warning(level_streaming::LogLevelStreaming,
                         "Level {Level} has placements of type {Type} without a placement hook; "
                         "they get no streaming descriptors and the level cannot be streamed",
                         asset_.value, type);
            return missingHooks.TryPushBack(type);
        }

        auto instance = hook->instance(element);
        if (!instance) {
            return Result<void>::Failure(instance.Error());
        }

        // 빈 Guid 원소는 다시 매기지 않는 손상 값이다 — 가리킬 수 없어 행도 없다.
        if (instance.Value() == Guid{}) {
            return Result<void>::Success();
        }

        auto row = AddRow(StreamingDescriptorKind::Placement, instance.Value(), type);
        if (!row) {
            return Result<void>::Failure(row.Error());
        }

        auto inserted = placementRows_.Insert(instance.Value(), row.Value());
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        return Result<void>::Success();
    }

    // actor가 쿠킹 본문에 남는 저장 Actor인지다. type에 그 클래스를 준다.
    Result<bool> SurvivesCook(ObjectHandle actor, TypeId& type) const noexcept {
        auto lease = registry_.AcquireType(access_, actor);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        type = lease.Value().Id();
        if (HasFlag(lease.Value().Schema().flags, TypeFlags::EditorOnly)) {
            return Result<bool>::Success(false);
        }

        auto unsaveable = IsUnsaveableObject(registry_, access_, actor, lease.Value());
        if (!unsaveable) {
            return Result<bool>::Failure(unsaveable.Error());
        }

        return Result<bool>::Success(!unsaveable.Value());
    }

    Result<bool> IsMapSingleton(ObjectHandle actor) const noexcept {
        auto type = registry_.AcquireType(access_, actor);
        if (!type) {
            return Result<bool>::Failure(type.Error());
        }

        return Result<bool>::Success(type.Value().IsA(ObjectTypeIdOf<WorldSettings>()) ||
                                     type.Value().IsA(ObjectTypeIdOf<LevelScript>()));
    }

    Result<void> ReadActor(ObjectHandle handle, ActorFacts& facts) noexcept {
        return world_.With<Actor>(handle, [&](Actor& actor) noexcept -> Result<void> {
            facts.entity = actor.GetEntityGuid();
            facts.root = actor.RootComponent();
            facts.spatial = actor.CanBeSpatiallyLoaded();
#if ROCKS_WITH_EDITOR_DATA
            facts.grid = actor.RuntimeGrid();
            facts.spatial = facts.spatial && actor.IsSpatiallyLoaded();
            for (const SoftObjectRef<Object>& layer : actor.WorldLayers()) {
                if (layer.asset.IsNull()) {
                    continue;
                }

                if (auto pushed = facts.layers.TryPushBack(layer.asset); !pushed) {
                    return pushed;
                }
            }
#endif
            return facts.components.TryAppend(actor.Components());
        });
    }

    // component의 레벨 좌표 bounds를 box에 더한다(크기가 0이면 더하지 않는다 — 그린 것도 부딪힐
    // 것도 없는 Component의 위치가 상자를 넓히지 않게).
    Result<void> AddComponentBounds(ObjectHandle component, LevelBox& box) noexcept {
        auto type = registry_.AcquireType(access_, component);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (!type.Value().IsA(ObjectTypeIdOf<SceneComponent>())) {
            return Result<void>::Success();
        }

        auto stripped = IsUnderEditorOnlyClass(registry_, access_, component);
        if (!stripped) {
            return Result<void>::Failure(stripped.Error());
        }

        if (stripped.Value()) {
            return Result<void>::Success();
        }

        return world_.With<SceneComponent>(
            component, [&](SceneComponent& scene) noexcept -> Result<void> {
                ComponentBounds bounds;
                auto placed = scene.TryWorldTransform();
                if (levelMoved_ && placed) {
                    const Transform at = RemoveLevelTransformFrom(levelTransform_, placed.Value(),
                                                                  LevelTransformParts::All());
                    if (!scene.TryBoundsFromAssets(at, assetBounds_, bounds)) {
                        bounds = scene.CalcBounds(at);
                    }
                } else {
                    if (!scene.TryWorldBoundsFromAssets(assetBounds_, bounds)) {
                        bounds = scene.Bounds();
                    }

                    if (levelMoved_) {
                        // TRS로 나눌 수 없는 Transform(shear)은 월드 상자를 옮긴다(더 넓은
                        // 상자).
                        auto inverse = levelTransform_.ToMatrix().TryInverse();
                        if (!inverse) {
                            return Result<void>::Failure(inverse.Error());
                        }

                        bounds = TransformComponentBounds(bounds, inverse.Value());
                    }
                }

                const bool empty = bounds.boxExtent.x == 0.0 && bounds.boxExtent.y == 0.0 &&
                                   bounds.boxExtent.z == 0.0;
                if (!empty && bounds.origin.IsFinite() && bounds.boxExtent.IsFinite()) {
                    box.Add(bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent);
                }

                return Result<void>::Success();
            });
    }

    // component가 만든 자식 Actor의 bounds를 box에 더한다(UE ForEachStreamingRelevantComponent의
    // bIncludeFromChildActors). 자식은 저장하지 않아 자기 행이 없고, 부모의 셀과 함께 생기고
    // 없어진다. 자식의 자식까지 본다(깊이는 ChildActorComponent::MaxChildActorDepth로 묶여 있다).
    Result<void> AddChildActorBounds(ObjectHandle component, LevelBox& box) noexcept {
        const ObjectHandle child = world_.ChildActorOf(component);
        if (child.IsNull()) {
            return Result<void>::Success();
        }

        // 쿠킹이 빼는 컴포넌트는 실행 중에 자식을 만들지 않는다.
        auto stripped = IsUnderEditorOnlyClass(registry_, access_, component);
        if (!stripped) {
            return Result<void>::Failure(stripped.Error());
        }

        if (stripped.Value()) {
            return Result<void>::Success();
        }

        Array<ObjectHandle> components(allocator_);
        auto read = world_.With<Actor>(
            child, [&](Actor& actor) noexcept { return components.TryAppend(actor.Components()); });
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        for (const ObjectHandle part : components) {
            if (part.IsNull()) {
                continue;
            }

            if (auto added = AddComponentBounds(part, box); !added) {
                return added;
            }

            if (auto added = AddChildActorBounds(part, box); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // facts Actor의 bounds를 box에 더한다. 크기 있는 Component가 없으면 root 위치의 점이다. 위치를
    // 알 수 없으면 거짓이다.
    Result<bool> AddActorBounds(const ActorFacts& facts, LevelBox& box) noexcept {
        LevelBox own;
        for (const ObjectHandle component : facts.components) {
            if (component.IsNull()) {
                continue;
            }

            if (auto added = AddComponentBounds(component, own); !added) {
                return Result<bool>::Failure(added.Error());
            }

            if (auto added = AddChildActorBounds(component, own); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }

        if (!own.filled && !facts.root.IsNull()) {
            auto located =
                world_.With<SceneComponent>(facts.root, [&](SceneComponent& root) noexcept {
                    Vec3d location = root.WorldLocation();
                    if (levelMoved_) {
                        auto local = levelTransform_.TryInverseTransformPoint(location);
                        if (!local) {
                            return Result<void>::Failure(local.Error());
                        }

                        location = local.Value();
                    }

                    if (location.IsFinite()) {
                        own.Add(location, location);
                    }

                    return Result<void>::Success();
                });
            if (!located) {
                return Result<bool>::Failure(located.Error());
            }
        }

        if (own.filled) {
            box.Add(own.min, own.max);
        }

        return Result<bool>::Success(own.filled);
    }

    Result<void> WriteGridAndLayers(ActorFacts& facts, StreamingActorDescriptor& row) noexcept {
        auto text = AcquireNameFieldText(registry_.Names(), facts.grid, allocator_);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto assigned = row.runtimeGrid.TryAssign(text.Value().View()); !assigned) {
            return assigned;
        }

        if (auto sorted = SortUnique(facts.layers, &AssetOrder); !sorted) {
            return sorted;
        }

        row.worldLayers.Clear();
        if (auto copied = row.worldLayers.TryAppend(facts.layers.View()); !copied) {
            return copied;
        }

        return out_.layers.TryAppend(facts.layers.View());
    }

    void NoteUnplaced(const Guid& entity) noexcept {
        if (unplaced_ == 0) {
            firstUnplaced_ = entity;
        }

        ++unplaced_;
    }

    Result<void> AddActorRow(ObjectHandle actor) noexcept {
        if (actor.IsNull()) {
            return Result<void>::Success();
        }

        TypeId type{};
        auto survives = SurvivesCook(actor, type);
        if (!survives) {
            return Result<void>::Failure(survives.Error());
        }

        if (!survives.Value()) {
            return Result<void>::Success();
        }

        ActorFacts facts(allocator_);
        if (auto read = ReadActor(actor, facts); !read) {
            return read;
        }

        // WorldSettings와 레벨 스크립트는 맵에 늘 있어야 하므로 층으로 끌 수 없다.
        auto fixed = IsMapSingleton(actor);
        if (!fixed) {
            return Result<void>::Failure(fixed.Error());
        }

        if (fixed.Value()) {
            facts.layers.Clear();
        }

        auto row = AddRow(StreamingDescriptorKind::Actor, facts.entity, type);
        if (!row) {
            return Result<void>::Failure(row.Error());
        }

        auto placed = AddActorBounds(facts, boxes_[row.Value()]);
        if (!placed) {
            return Result<void>::Failure(placed.Error());
        }

        StreamingActorDescriptor& written = out_.descriptors[row.Value()];
        written.spatiallyLoaded = facts.spatial && placed.Value();
        if (facts.spatial && !placed.Value()) {
            NoteUnplaced(facts.entity);
        }

        if (auto filled = WriteGridAndLayers(facts, written); !filled) {
            return filled;
        }

        // 쿠킹이 빼는 Actor는 여기 오지 않는다.
        if (auto added = AddLevelInstance(actor, facts, facts.entity, false); !added) {
            return added;
        }

        if (auto inserted = actorRows_.Insert(actor, row.Value()); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        return rowActors_.TryPushBack(RowActor{actor, row.Value()});
    }

    // actor가 레벨 인스턴스면 행을 더한다. entity는 그 스트리밍 행의 entity다. 배치가 펼친
    // 인스턴스(expanded)는 굽지 않으므로 runtimeBehavior와 무관하게 따로 읽는 쪽이다. 자리는 실행
    // 때 레벨을 놓는 값과 같은 성분별 월드 Transform이다(LevelInstanceSubsystem — 부모 사슬에
    // shear가 있어도 정해진다).
    Result<void> AddLevelInstance(ObjectHandle actor, const ActorFacts& facts, const Guid& entity,
                                  bool expanded) noexcept {
        auto instance = LevelInstanceOf(registry_, access_, actor);
        if (!instance) {
            return Result<void>::Failure(instance.Error());
        }

        if (instance.Value().level.IsNull()) {
            return Result<void>::Success();
        }

        LevelInstanceRow row;
        row.entity = entity;
        row.level = instance.Value().level;
        if (!facts.root.IsNull()) {
            auto placed =
                world_.With<SceneComponent>(facts.root, [&](SceneComponent& root) noexcept {
                    row.transform.rotation = root.WorldQuaternion();
                    row.transform.translation = root.WorldLocation();
                    row.transform.scale = root.WorldScale3D();
                    return Result<void>::Success();
                });
            if (!placed) {
                return placed;
            }

            if (levelMoved_) {
                row.transform = RemoveLevelTransformFrom(levelTransform_, row.transform,
                                                         LevelTransformParts::All());
            }
        }

        const bool embedded =
            !expanded && instance.Value().behavior == LevelInstanceRuntimeBehavior::Embedded;
        return embedded ? out_.embeddedLevels.TryPushBack(row)
                        : out_.standaloneLevels.TryPushBack(row);
    }

    // 펼친 Actor의 값을 그 배치 행에 합친다. 배치가 아닌 실행 중 생성 Actor는 저장하지 않으므로
    // 넘어간다.
    Result<void> MergeExpandedActor(ObjectHandle actor) noexcept {
        if (actor.IsNull()) {
            return Result<void>::Success();
        }

        const LevelPlacementMember member = world_.GetPlacementMember(actor);
        const uint32* found =
            member.instance == Guid{} ? nullptr : placementRows_.Find(member.instance);
        if (found == nullptr) {
            return Result<void>::Success();
        }

        const uint32 index = *found;
        auto type = registry_.AcquireType(access_, actor);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        // 쿠킹이 빼는 Actor는 bounds·참조에 들지 않는다.
        if (HasFlag(type.Value().Schema().flags, TypeFlags::EditorOnly)) {
            return Result<void>::Success();
        }

        ActorFacts facts(allocator_);
        if (auto read = ReadActor(actor, facts); !read) {
            return read;
        }

        auto placed = AddActorBounds(facts, boxes_[index]);
        if (!placed) {
            return Result<void>::Failure(placed.Error());
        }

        StreamingActorDescriptor& row = out_.descriptors[index];
        row.spatiallyLoaded = row.spatiallyLoaded && facts.spatial && placed.Value();
        if (facts.spatial && !placed.Value()) {
            NoteUnplaced(facts.entity);
        }

        if (auto added = AddLevelInstance(actor, facts, row.entity, true); !added) {
            return added;
        }

        // 배치 하나는 한 셀에 들므로 격자·층은 첫 Actor의 값이다.
        if (member.first) {
            if (auto filled = WriteGridAndLayers(facts, row); !filled) {
                return filled;
            }
        }

        return rowActors_.TryPushBack(RowActor{actor, index});
    }

    // target이 든 행 번호다(이 Level의 행이 아니거나 쿠킹에서 사라지면 거짓).
    Result<bool> FindRow(ObjectHandle target, uint32& row) const noexcept {
        auto stripped = IsUnderEditorOnlyClass(registry_, access_, target);
        if (!stripped) {
            // 죽은 weak 대상은 쿠킹에서도 null이다.
            if (stripped.Error() == ErrorCode::StaleHandle ||
                stripped.Error() == ErrorCode::Destroyed) {
                return Result<bool>::Success(false);
            }

            return Result<bool>::Failure(stripped.Error());
        }

        if (stripped.Value()) {
            return Result<bool>::Success(false);
        }

        for (ObjectHandle current = target; !current.IsNull();) {
            auto type = registry_.AcquireType(access_, current);
            if (!type) {
                return Result<bool>::Failure(type.Error());
            }

            if (type.Value().IsA(ObjectTypeIdOf<Actor>())) {
                if (const uint32* own = actorRows_.Find(current)) {
                    row = *own;
                    return Result<bool>::Success(true);
                }

                const LevelPlacementMember member = world_.GetPlacementMember(current);
                const uint32* placed =
                    member.instance == Guid{} ? nullptr : placementRows_.Find(member.instance);
                if (placed != nullptr && InThisLevel(current)) {
                    row = *placed;
                    return Result<bool>::Success(true);
                }

                return Result<bool>::Success(false);
            }

            auto outer = registry_.GetOuter(access_, current);
            if (!outer) {
                return Result<bool>::Failure(outer.Error());
            }

            current = outer.Value();
        }

        return Result<bool>::Success(false);
    }

    bool InThisLevel(ObjectHandle actor) const noexcept {
        auto owner = world_.GetActorLevel(actor);
        return owner && owner.Value() == level_;
    }

    Result<void> AddReferences(const RowActor& entry) noexcept {
        targets_.Clear();
        // 펼친 Actor의 느슨한 참조는 배치의 재정의가 담는다. 재정의는 배치를 펼칠 때 풀리므로
        // 대상과 함께 있어야 한다.
        const LooseReferences loose =
            out_.descriptors[entry.row].kind == StreamingDescriptorKind::Placement
                ? LooseReferences::Include
                : LooseReferences::Skip;
        if (auto collected =
                CollectActorReferences(registry_, access_, entry.actor, targets_, loose);
            !collected) {
            return collected;
        }

        for (const ObjectHandle target : targets_) {
            uint32 row = 0;
            auto found = FindRow(target, row);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            if (!found.Value() || row == entry.row) {
                continue;
            }

            const Guid entity = out_.descriptors[row].entity;
            if (auto pushed = out_.descriptors[entry.row].references.TryPushBack(entity); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Finish() noexcept {
        usize unexpanded = 0;
        for (usize index = 0; index < out_.descriptors.Size(); ++index) {
            StreamingActorDescriptor& row = out_.descriptors[index];
            const LevelBox& box = boxes_[index];
            row.boundsMin = box.min;
            row.boundsMax = box.max;
            if (!box.filled) {
                // 펼치지 못했거나 쿠킹에 남는 Actor가 없는 배치는 위치를 모른다(위치 모르는
                // Actor는 이미 껐다).
                unexpanded += row.kind == StreamingDescriptorKind::Placement ? 1 : 0;
                row.spatiallyLoaded = false;
            }

            if (auto sorted = SortUnique(row.references, &GuidOrder); !sorted) {
                return sorted;
            }
        }

        algo::Sort(out_.descriptors.View(), &StreamingDescriptorLess);
        if (auto sorted = SortUnique(out_.layers, &AssetOrder); !sorted) {
            return sorted;
        }

        algo::Sort(out_.embeddedLevels.View(), &LevelInstanceRowLess);
        algo::Sort(out_.standaloneLevels.View(), &StandaloneLevelRowLess);

        ReportAlwaysLoaded(unexpanded);
        return Result<void>::Success();
    }

    // 위치를 몰라 항상 로드가 된 행을 알린다. 스트리밍을 켠 레벨에서만 결과가 달라지므로 끈 레벨은
    // Info다.
    void ReportAlwaysLoaded(usize unexpanded) const noexcept {
        static constexpr char Unplaced[] =
            "Level {Level} has {Count} actors with no usable location (first: {Actor}); they are "
            "always loaded when the level is streamed";
        static constexpr char Unexpanded[] =
            "Level {Level} has {Count} placements without an actor that has a location; they are "
            "always loaded when the level is streamed";
        if (unplaced_ != 0) {
            if (out_.enabled) {
                Log::Warning(LogLevelStreaming, Unplaced, asset_.value, unplaced_, firstUnplaced_);
            } else {
                Log::Info(LogLevelStreaming, Unplaced, asset_.value, unplaced_, firstUnplaced_);
            }
        }

        if (unexpanded != 0) {
            if (out_.enabled) {
                Log::Warning(LogLevelStreaming, Unexpanded, asset_.value, unexpanded);
            } else {
                Log::Info(LogLevelStreaming, Unexpanded, asset_.value, unexpanded);
            }
        }
    }

    Allocator& allocator_;
    World& world_;
    ObjectRegistry& registry_;
    const ObjectAccessContext access_;
    ObjectHandle level_;
    AssetId asset_;
    const AssetTypeHookTable* hooks_;
    AssetBoundsReader& assetBounds_;
    LevelStreamingDraft& out_;
    Transform levelTransform_ = Transform::Identity();
    bool levelMoved_ = false;
    Array<ObjectHandle> actors_;
    Array<ObjectHandle> spawned_;
    Array<ObjectHandle> targets_;
    Array<RowActor> rowActors_;
    HashMap<ObjectHandle, uint32> actorRows_;
    HashMap<Guid, uint32> placementRows_;
    // descriptors와 같은 번호의 상자다.
    Array<LevelBox> boxes_;
    usize unplaced_ = 0;
    Guid firstUnplaced_;
};

// level의 Component가 크기를 기다리는 에셋을 bounds에 모은다. EditorOnly Component는 행에 들지
// 않으므로 묻지 않는다.
Result<void> GatherAssetBounds(Allocator& allocator, World& world, ObjectHandle level,
                               AssetBoundsReader& bounds) noexcept {
    Array<ObjectHandle> actors(allocator);
    auto listed = world.With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
        if (auto copied = actors.TryAppend(owner.Actors()); !copied) {
            return copied;
        }

        return actors.TryAppend(owner.SpawnedActors());
    });
    if (!listed) {
        return listed;
    }

    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    Array<ObjectHandle> components(allocator);
    for (const ObjectHandle actor : actors) {
        if (actor.IsNull()) {
            continue;
        }

        components.Clear();
        auto copied = world.With<Actor>(
            actor, [&](Actor& owner) noexcept { return components.TryAppend(owner.Components()); });
        if (!copied) {
            return copied;
        }

        for (const ObjectHandle component : components) {
            if (component.IsNull()) {
                continue;
            }

            auto type = registry.AcquireType(access, component);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            if (!type.Value().IsA(ObjectTypeIdOf<SceneComponent>())) {
                continue;
            }

            auto stripped = IsUnderEditorOnlyClass(registry, access, component);
            if (!stripped) {
                return Result<void>::Failure(stripped.Error());
            }

            if (stripped.Value()) {
                continue;
            }

            auto asked = world.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
                ComponentBounds ignored;
                (void)scene.TryWorldBoundsFromAssets(bounds, ignored);
                return Result<void>::Success();
            });
            if (!asked) {
                return asked;
            }
        }
    }

    return bounds.GatherResult();
}

} // namespace level_streaming

Result<void> DraftLevelStreaming(Allocator& allocator, World& world, ObjectHandle level,
                                 AssetId asset, EditorPackageSet& packages,
                                 const AssetTypeHookTable* hooks,
                                 LevelStreamingDraft& out) noexcept {
    out.enabled = false;
    out.descriptors.Clear();
    out.layers.Clear();
    out.embeddedLevels.Clear();
    out.standaloneLevels.Clear();
    AssetBoundsReader assetBounds(allocator);
    {
        ObjectAccessScope scope(world.Access());
        if (auto gathered =
                level_streaming::GatherAssetBounds(allocator, world, level, assetBounds);
            !gathered) {
            return gathered;
        }
    }

    // 에셋 객체와 World 객체를 빌리는 범위를 겹치지 않는다.
    if (auto read = assetBounds.Read(packages, hooks); !read) {
        return read;
    }

    if (const auto missing = assetBounds.FindMissing(); missing.count != 0) {
        Log::Warning(level_streaming::LogLevelStreaming,
                     "Level {Level} uses {Count} assets whose size could not be read (first: "
                     "{Asset}, {Error}); their components do not widen the streaming bounds",
                     asset.value, static_cast<uint64>(missing.count), missing.first.value,
                     ErrorCodeName(missing.error));
    }

    ObjectAccessScope scope(world.Access());
    level_streaming::DescriptorBuilder builder(allocator, world, level, asset, hooks, assetBounds,
                                               out);
    return builder.Build();
}

Result<void> ReadSavedLevelStreaming(EditorPackageSet& packages, AssetId asset,
                                     LevelStreamingDraft& out) noexcept {
    out.enabled = false;
    out.descriptors.Clear();
    out.layers.Clear();
    out.embeddedLevels.Clear();
    out.standaloneLevels.Clear();
#if ROCKS_WITH_EDITOR_DATA
    const EditorPackageInfo* info = packages.Find(asset);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const ObjectAccessContext access = packages.Access();
    ObjectAccessScope scope(access);
    auto object = packages.Registry().FindChild(access, info->package, StringView());
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto borrowed = packages.Registry().Resolve<LevelAsset>(access, object.Value());
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const LevelAsset& saved = *value.Value();
    auto copied = CopyStreamingDescriptors(saved.streamingDescriptors.View(), out.descriptors);
    if (copied) {
        copied = out.embeddedLevels.TryAppend(saved.embeddedLevels.View());
    }

    if (copied) {
        copied = out.standaloneLevels.TryAppend(saved.standaloneLevels.View());
    }

    out.enabled = copied.IsOk() && saved.streaming;
    return copied;
#else
    (void)packages;
    (void)asset;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> CheckWorldLayerAssets(EditorPackageSet& set, AssetId asset, Span<const AssetId> layers,
                                   AssetId& wrong) noexcept {
    for (const AssetId& layer : layers) {
        auto indexed = set.Index()->FindById(layer);
        if (!indexed) {
            if (indexed.Error() == ErrorCode::NotFound) {
                continue;
            }

            return Result<void>::Failure(indexed.Error());
        }

        if (indexed.Value()->type != GeneratedType<WorldLayerAsset>::Id()) {
            Log::Error(level_streaming::LogLevelStreaming,
                       "Level {Level} uses asset {Layer} as a world layer, but it is not a world "
                       "layer asset",
                       asset.value, layer.value);
            wrong = layer;
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::level_detail
