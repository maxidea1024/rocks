#include "MeshBatchSources.h"

#include "MeshBatchLog.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <LevelMeshBatching/LevelMeshBatchContents.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabLimits.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/LevelTransform.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::mesh_batch {

namespace {

// 최상위 원본 레벨의 인스턴스 Guid 도메인이다(MB5).
constexpr StringView SourceLevelDomain = "Rocks.LevelMeshBatching.Source.v1";

StringView SkipReasonText(MeshBatchSkipReason reason) noexcept {
    switch (reason) {
    case MeshBatchSkipReason::DerivedClass:
        return "its class adds behavior to the static mesh component";
    case MeshBatchSkipReason::NoMesh:
        return "it has no mesh";
    case MeshBatchSkipReason::Sheared:
        return "its world transform is sheared";
    case MeshBatchSkipReason::SimulatesPhysics:
        return "it simulates physics";
    case MeshBatchSkipReason::ObjectReference:
        return "it refers to another object or has event bindings";
    case MeshBatchSkipReason::InvalidTransform:
        return "its world transform is not finite or has a zero scale";
    case MeshBatchSkipReason::InvalidCustomData:
        return "its instance custom data is not finite";
    case MeshBatchSkipReason::OwnerState:
        break;
    }

    return "its actor is disabled, has a life span or is saved with the world";
}

// 열린 결과가 빠짐없는지다(MB7).
bool IsCompleteLevel(const LevelOpenResult& opened) noexcept {
    return !opened.readOnly && opened.skippedObjects == 0 && opened.droppedEntries == 0 &&
           opened.failedActors == 0 && opened.failedPlacements == 0 &&
           opened.orphanedReferences == 0 && opened.unkeptPlacements == 0 &&
           opened.failedComponentData == 0 && opened.retypedFields == 0;
}

bool IsFiniteData(Span<const float> values) noexcept {
    for (const float value : values) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return true;
}

bool IsFiniteNonZero(const Transform& transform) noexcept {
    return IsAcceptableLevelTransform(transform);
}

} // namespace

SourceCollector::SourceCollector(Allocator& allocator, EditorLevelWorld& world,
                                 MeshBatchReport& report) noexcept
    : allocator_(allocator), world_(world), report_(report), recorder_(allocator),
      tasks_(allocator), meshes_(allocator) {
}

Result<void> SourceCollector::CheckContaining(AssetId level) noexcept {
    if (containing_.IsNull() || level != containing_) {
        return Result<void>::Success();
    }

    Log::Error(LogMeshBatch,
               "The source of the mesh batch contains level {Level}, where the batch is placed, so "
               "it cannot be batched",
               level.value);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> SourceCollector::Collect(AssetId level, AssetId containing,
                                      AssetDiagnostic* failure) noexcept {
    containing_ = containing;
    if (auto allowed = CheckContaining(level); !allowed) {
        return allowed;
    }

    if (auto ready = recorder_.Open(world_.Get()); !ready) {
        return ready;
    }

    LevelTask top(allocator_);
    top.level = level;
    const GuidByteArray source = GuidBytes(level.value);
    const Span<const uint8> parts[] = {source.View()};
    top.instance = DeriveGuid(SourceLevelDomain, parts);
    if (!tasks_.TryPushBack(Move(top))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 여는 순서는 결과에 영향이 없다(모은 뒤 정렬한다).
    while (!tasks_.IsEmpty()) {
        auto task = tasks_.TryPopBack();
        if (!task) {
            return Result<void>::Failure(task.Error());
        }

        if (auto opened = OpenLevel(task.Value(), failure); !opened) {
            return opened;
        }
    }

    return Result<void>::Success();
}

Result<void> SourceCollector::OpenLevel(const LevelTask& task, AssetDiagnostic* failure) noexcept {
    LevelInstanceOpen place;
    place.transform = task.transform;
    place.instance = task.instance;
    auto opened = world_.OpenLevelInstance(task.level, place, failure);
    if (!opened) {
        Log::Error(LogMeshBatch, "Level {Level} could not be opened for batching: {Error}",
                   task.level.value, ErrorCodeName(opened.Error()));
        // 안쪽 레벨이 없는 것은 원본이 온전하지 않은 것이다.
        const bool isMissingInner =
            !task.ancestors.IsEmpty() && opened.Error() == ErrorCode::NotFound;
        return Result<void>::Failure(isMissingInner ? ErrorCode::DependencyFailed : opened.Error());
    }

    if (!IsCompleteLevel(opened.Value())) {
        Log::Error(LogMeshBatch,
                   "Level {Level} did not open completely, so its meshes are not batched; open and "
                   "fix the level first",
                   task.level.value);
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    // 순회 중에 다른 레벨을 열지 않도록 먼저 모은다. 놓은 prefab의 Actor는 SpawnedActors에 있다.
    World& world = world_.Get();
    Array<ObjectHandle> actors(allocator_);
    if (auto listed = world.With<Level>(opened.Value().level,
                                        [&](Level& level) noexcept -> Result<void> {
                                            if (auto placed = actors.TryAppend(level.Actors());
                                                !placed) {
                                                return placed;
                                            }

                                            return actors.TryAppend(level.SpawnedActors());
                                        });
        !listed) {
        return listed;
    }

    for (const ObjectHandle actor : actors) {
        // 자식 Actor는 저장하지 않고 레벨을 열 때마다 컴포넌트가 다시 만든다. 묶으면 메시가 둘이
        // 된다.
        if (!world.ParentComponentOf(actor).IsNull()) {
            continue;
        }

        if (auto collected = CollectActor(actor, task); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<void> SourceCollector::ReadActorName(ObjectHandle actor, String& out) noexcept {
    World& world = world_.Get();
    if (auto labeled = world.With<Actor>(
            actor, [&](Actor& value) noexcept { return out.TryAssign(value.Label()); });
        !labeled || !out.IsEmpty()) {
        return labeled;
    }

    auto type = world.Objects().AcquireType(world.Access(), actor);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const Span<const char> name = type.Value().Schema().name;
    return out.TryAssign(ShortTypeName(StringView(name.Data(), name.Size())));
}

void SourceCollector::LogCycle(const LevelTask& inner, AssetId level) noexcept {
    // 바깥부터 다시 만난 레벨까지다. 글을 만들지 못해도 오류 줄은 남긴다.
    constexpr usize ChainBytes = 512;
    StringBuilder<ChainBytes> chain(allocator_);
    bool written = true;
    for (const AssetId& ancestor : inner.ancestors) {
        written = written && chain.TryAppendFormat("{} > ", ancestor.value).IsOk();
    }

    written = written && chain.TryAppendFormat("{}", level.value).IsOk();

    Log::Error(LogMeshBatch, "Level {Level} contains itself, so it cannot be batched: {Chain}",
               level.value, written ? chain.View() : StringView());
}

// 놓은 레벨을 굽지 않는다고 알린다.
Result<void> SourceCollector::ReportPlacedLevel(ObjectHandle actor) noexcept {
    SkippedMeshComponent skipped{world_.Get().GetEntityId(actor), String(allocator_),
                                 MeshBatchSkipReason::OwnerState};
    if (auto named = ReadActorName(actor, skipped.name); !named) {
        return named;
    }

    Log::Warning(LogMeshBatch, "The level placed by {Actor} is not batched: {Reason}",
                 skipped.name.View(), SkipReasonText(skipped.reason));
    return report_.skipped.TryPushBack(Move(skipped));
}

Result<bool> SourceCollector::PushPlaced(ObjectHandle actor, bool isBatch, bool hasLifeSpan,
                                         const OwnerValues& owner,
                                         const LevelTask& outer) noexcept {
    World& world = world_.Get();
    AssetId level;
    auto read =
        isBatch ? world.With<LevelMeshBatchActor>(
                      actor,
                      [&](LevelMeshBatchActor& value) noexcept { level = value.sourceLevel.asset; })
                : world.With<LevelInstanceActor>(actor, [&](LevelInstanceActor& value) noexcept {
                      level = value.level.asset;
                  });
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    if (level.IsNull()) {
        if (!isBatch) {
            return Result<bool>::Success(false);
        }

        Log::Error(LogMeshBatch,
                   "Mesh batch actor {Actor} in level {Level} has no source level, so its meshes "
                   "cannot be read again",
                   world.GetEntityId(actor), outer.level.value);
        return Result<bool>::Failure(ErrorCode::DependencyFailed);
    }

    // 수명이 끝나면 놓은 레벨도 내려간다. 구우면 메시가 끝까지 남는다.
    if (!isBatch && hasLifeSpan) {
        auto reported = ReportPlacedLevel(actor);
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    }

    // 놓은 레벨의 Actor는 LevelInstanceActor의 값을 따르지 않는다. 바깥 묶음의 값만 이어진다.
    auto pushed = PushInner(actor, level, isBatch ? owner : outer.batch, outer);
    return pushed ? Result<bool>::Success(true) : Result<bool>::Failure(pushed.Error());
}

Result<void> SourceCollector::PushInner(ObjectHandle actor, AssetId level, const OwnerValues& batch,
                                        const LevelTask& outer) noexcept {
    World& world = world_.Get();
    LevelTask inner(allocator_);
    inner.batch = batch;
    if (!inner.ancestors.TryAppend(outer.ancestors.View()) ||
        !inner.ancestors.TryPushBack(outer.level)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto allowed = CheckContaining(level); !allowed) {
        return allowed;
    }

    for (const AssetId& ancestor : inner.ancestors) {
        if (ancestor == level) {
            LogCycle(inner, level);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (inner.ancestors.Size() > MaxPrefabNestingDepth) {
        Log::Error(LogMeshBatch, "Levels are nested more than {Limit} deep at level {Level}",
                   MaxPrefabNestingDepth, level.value);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    auto placed = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& value) noexcept { return value.TryWorldTransform(); });
    if (!placed || !IsFiniteNonZero(placed.Value())) {
        Log::Error(LogMeshBatch,
                   "Level {Level} cannot be placed by actor {Actor}: the transform is sheared, not "
                   "finite or has a zero scale",
                   level.value, world.GetEntityId(actor));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    inner.level = level;
    inner.transform = placed.Value();
    inner.instance = LevelInstanceSubsystem::DeriveLevelInstanceGuid(world.GetEntityId(actor));
    return tasks_.TryPushBack(Move(inner));
}

Result<void> SourceCollector::CollectActor(ObjectHandle actor, const LevelTask& task) noexcept {
    World& world = world_.Get();
    auto type = world.Objects().AcquireType(world.Access(), actor);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const TypeSchema& schema = type.Value().Schema();
    if ((schema.flags & static_cast<uint32>(TypeFlags::EditorOnly)) != 0) {
        return Result<void>::Success();
    }

    OwnerValues owner;
    bool canBatch = true;
    bool hasLifeSpan = false;
    MeshBatchActorLoss losses = MeshBatchActorLoss::None;
    Array<ObjectHandle> components(allocator_);
    auto read = world.With<Actor>(actor, [&](Actor& value) noexcept -> Result<void> {
        owner.hidden = value.IsHidden() || task.batch.hidden;
        owner.disablesCollision = !value.GetActorEnableCollision() || task.batch.disablesCollision;
        hasLifeSpan = value.InitialLifeSpan() > 0.0;
        canBatch = value.IsEnabled() && !hasLifeSpan && !value.SavesWithWorld();
        if (!value.Tags().IsEmpty()) {
            losses = losses | MeshBatchActorLoss::Tags;
        }

        if (!value.WorldLayers().IsEmpty() || !value.RuntimeGrid().IsNone() ||
            !value.IsSpatiallyLoaded()) {
            losses = losses | MeshBatchActorLoss::Streaming;
        }

        if (!value.IncludesInHlod() || !value.HlodLayer().IsNull()) {
            losses = losses | MeshBatchActorLoss::Hlod;
        }

        return components.TryAppend(value.Components());
    });
    if (!read) {
        return read;
    }

    if (schema.id != GeneratedType<Actor>::Id() &&
        schema.id != GeneratedType<StaticMeshActor>::Id() &&
        schema.id != GeneratedType<LevelInstanceActor>::Id() &&
        schema.id != GeneratedType<LevelMeshBatchActor>::Id()) {
        losses = losses | MeshBatchActorLoss::ClassBehavior;
    }

    // 놓은 레벨은 그 레벨을 열어 읽는다. 구워 둔 묶음도 구운 값 대신 원본을 다시 읽는다. 구운 뒤
    // 원본이 바뀌었을 수 있다. 묶을 수 없는 Actor의 묶음은 구운 컴포넌트를 남기고 보고한다.
    const bool readsSource =
        canBatch && type.Value().IsNativeA(NativeTypeKey<LevelMeshBatchActor>());
    const bool placesLevel = type.Value().IsNativeA(NativeTypeKey<LevelInstanceActor>());
    bool batched = false;
    if (readsSource || placesLevel) {
        auto pushed = PushPlaced(actor, readsSource, hasLifeSpan, owner, task);
        if (!pushed) {
            return Result<void>::Failure(pushed.Error());
        }

        batched = pushed.Value();
    }

    for (const ObjectHandle component : components) {
        if (readsSource) {
            auto baked = IsBakedMeshBatchComponent(allocator_, world, component);
            if (!baked) {
                return Result<void>::Failure(baked.Error());
            }

            if (baked.Value()) {
                continue;
            }
        }

        auto taken = CollectMesh(component, actor, owner, canBatch);
        if (!taken) {
            return Result<void>::Failure(taken.Error());
        }

        batched = batched || taken.Value();
    }

    if (!batched || losses == MeshBatchActorLoss::None) {
        return Result<void>::Success();
    }

    ReducedMeshActor reduced{world.GetEntityId(actor), String(allocator_), losses};
    if (auto named = ReadActorName(actor, reduced.name); !named) {
        return named;
    }

    Log::Warning(LogMeshBatch,
                 "Actor {Actor} loses more than its meshes when batched (class behavior: "
                 "{Behavior}, tags: {Tags}, streaming values: {Streaming}, HLOD values: {Hlod})",
                 reduced.name.View(), HasLoss(losses, MeshBatchActorLoss::ClassBehavior),
                 HasLoss(losses, MeshBatchActorLoss::Tags),
                 HasLoss(losses, MeshBatchActorLoss::Streaming),
                 HasLoss(losses, MeshBatchActorLoss::Hlod));
    return report_.reduced.TryPushBack(Move(reduced));
}

Result<bool> SourceCollector::Skip(ObjectHandle actor, const SourceMesh& mesh,
                                   MeshBatchSkipReason reason) noexcept {
    String name(allocator_);
    auto named = ReadActorName(actor, name);
    if (named) {
        named = name.TryAppend(".");
    }

    if (named) {
        named = name.TryAppend(mesh.name.View());
    }

    if (!named) {
        return Result<bool>::Failure(named.Error());
    }

    Log::Warning(LogMeshBatch, "Component {Component} is not batched: {Reason}", name.View(),
                 SkipReasonText(reason));
    auto added = report_.skipped.TryPushBack(SkippedMeshComponent{mesh.actor, Move(name), reason});
    return added ? Result<bool>::Success(false) : Result<bool>::Failure(added.Error());
}

Result<bool> SourceCollector::CollectMesh(ObjectHandle component, ObjectHandle actor,
                                          const OwnerValues& owner, bool ownerCanBatch) noexcept {
    World& world = world_.Get();
    auto type = world.Objects().AcquireType(world.Access(), component);
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    const TypeSchema& schema = type.Value().Schema();
    if (!type.Value().IsNativeA(NativeTypeKey<StaticMeshComponent>()) ||
        (schema.flags & static_cast<uint32>(TypeFlags::EditorOnly)) != 0) {
        return Result<bool>::Success(false);
    }

    ++report_.sourceComponents;
    SourceMesh mesh(allocator_);
    mesh.actor = world.GetEntityId(actor);
    if (auto named = world.Objects().GetName(world.Access(), component, mesh.name); !named) {
        return Result<bool>::Failure(named.Error());
    }

    const bool isInstanced = schema.id == GeneratedType<InstancedStaticMeshComponent>::Id();
    if (!isInstanced && schema.id != GeneratedType<StaticMeshComponent>::Id()) {
        return Skip(actor, mesh, MeshBatchSkipReason::DerivedClass);
    }

    if (!ownerCanBatch) {
        return Skip(actor, mesh, MeshBatchSkipReason::OwnerState);
    }

    bool hasMesh = false;
    bool simulates = false;
    Mat4d placed = Mat4d::Identity();
    auto read =
        world.With<StaticMeshComponent>(component, [&](StaticMeshComponent& value) noexcept {
            hasMesh = !value.GetStaticMesh().IsNull();
            simulates = value.GetBodySettings().simulatePhysics;
            placed = value.WorldMatrix();
        });
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    if (!hasMesh) {
        return Skip(actor, mesh, MeshBatchSkipReason::NoMesh);
    }

    if (simulates) {
        return Skip(actor, mesh, MeshBatchSkipReason::SimulatesPhysics);
    }

    // 인스턴스마다의 월드 변환이다. 하나라도 나타낼 수 없으면 컴포넌트를 통째로 남긴다.
    Result<void> stored = Result<void>::Success();
    MeshBatchSkipReason reason = MeshBatchSkipReason::InvalidTransform;
    bool representable = true;
    const auto add = [&](const Mat4d& matrix) noexcept {
        auto transform = Transform::TryFromMatrix(matrix);
        if (!transform || !IsFiniteNonZero(transform.Value())) {
            representable = false;
            reason = !transform && transform.Error() == ErrorCode::Unsupported
                         ? MeshBatchSkipReason::Sheared
                         : MeshBatchSkipReason::InvalidTransform;
            return;
        }

        stored = mesh.transforms.TryPushBack(transform.Value());
    };
    if (isInstanced) {
        auto copied = world.With<InstancedStaticMeshComponent>(
            component, [&](InstancedStaticMeshComponent& value) noexcept {
                for (const InstancedStaticMeshInstanceData& data : value.PerInstanceSmData()) {
                    if (stored && representable) {
                        add(data.transform.ToMatrix() * placed);
                    }
                }

                mesh.customFloats = value.NumCustomDataFloats();
                if (stored) {
                    stored = mesh.customData.TryAppend(value.PerInstanceSmCustomData().View());
                }
            });
        if (!copied) {
            return Result<bool>::Failure(copied.Error());
        }
    } else {
        add(placed);
    }

    if (!stored) {
        return Result<bool>::Failure(stored.Error());
    }

    if (!representable) {
        return Skip(actor, mesh, reason);
    }

    if (!IsFiniteData(mesh.customData.View())) {
        return Skip(actor, mesh, MeshBatchSkipReason::InvalidCustomData);
    }

    ComponentRecord record(allocator_);
    if (auto encoded = recorder_.Encode(component, owner, record); !encoded) {
        return Result<bool>::Failure(encoded.Error());
    }

    if (record.skipped) {
        return Skip(actor, mesh, record.reason);
    }

    // 인스턴스가 없는 컴포넌트는 그릴 것이 없으므로 남길 것도 없다.
    if (mesh.transforms.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    mesh.record = Move(record.bytes);
    mesh.standsAlone = record.standsAlone;
    if (auto added = meshes_.TryPushBack(Move(mesh)); !added) {
        return Result<bool>::Failure(added.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::mesh_batch
