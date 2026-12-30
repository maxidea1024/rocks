#include "MeshBatchActor.h"

#include "MeshBatchLog.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <Object/ConstructionContext.h>
#include <AssetRuntime/Package.h>
#include <Object/FieldCodecHooks.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <ObjectSerialization/PartialRecord.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabAsset.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <Serialization/Archive.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldCreationPermit.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

namespace rocks::mesh_batch {

namespace {

// 새 Actor가 스스로 정하는 값이라 이어받지 않는다.
constexpr StringView ActorOwnFields[] = {"components", "rootComponent", "sceneRoot",
                                         "entityGuid", "sourceLevel",   "batchKey"};
// root는 늘 원점의 Static이다(MB1·MB14). 움직이는 root 밑에서는 Static 묶음이 떨어진다.
constexpr StringView RootOwnFields[] = {"attachParent", "relativeTransform", "mobility"};
constexpr StringView AttachParentField = "attachParent";
// 부착 부모 한 칸짜리 record에서 root를 가리키는 번호다.
constexpr uint32 RootReference = 1;

Guid BatchFieldId(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> shown = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(shown.Data(), shown.Size()) == name) {
            return field.id;
        }
    }

    return {};
}

// 저장한 의존 목록에 있어야 하는 에셋의 쓰임을 모은다.
class SoftUseHooks final : public FieldCodecHooks {
public:
    explicit SoftUseHooks(Array<WorldBodySoftUse>& uses) noexcept : uses_(uses) {
    }

    Result<void> CollectSoftReference(const SoftReferenceInfo& info) noexcept override {
        if (HasFlag(info.effectiveFlags, FieldFlags::EditorOnly)) {
            return Result<void>::Success();
        }

        WorldBodySoftUse use(uses_.GetAllocator());
        if (auto assigned = use.value.TryAssign(info.asset, info.objectPath); !assigned) {
            return assigned;
        }

        use.lazy = HasFlag(info.effectiveFlags, FieldFlags::LazyLoad);
        use.plain = !use.lazy;
        use.required = HasFlag(info.effectiveFlags, FieldFlags::Required);
        return uses_.TryPushBack(Move(use));
    }

private:
    Array<WorldBodySoftUse>& uses_;
};

Result<uint32> RejectStoredReference(ObjectHandle, bool, void* user) noexcept {
    *static_cast<bool*>(user) = true;
    return Result<uint32>::Failure(ErrorCode::Unsupported);
}

Result<ObjectHandle> RejectWire(uint32, bool, void*) noexcept {
    return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
}

// object의 값을 names만 빼고 record로 만들고, 가리키는 에셋을 uses에 더한다. 다른 객체를
// 가리키는 값이나 이벤트 바인딩이 있으면 InvalidArgument다. 사람이 더한 것이라 새 Actor로 옮길 수
// 없다.
Result<void> EncodeStored(Allocator& allocator, World& world, ObjectHandle object,
                          Span<const StringView> names, Array<uint8>& out,
                          Array<WorldBodySoftUse>& uses) noexcept {
    auto type = world.Objects().AcquireType(world.Access(), object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    Array<Guid> skipped(allocator);
    for (const StringView name : names) {
        const Guid id = BatchFieldId(type.Value().Schema(), name);
        if (id == Guid{}) {
            // 필드 이름이 바뀌었는데 여기를 고치지 않은 것이다.
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (!skipped.TryPushBack(id)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    bool holdsReference = false;
    ObjectRecordReferences references;
    references.number = &RejectStoredReference;
    references.user = &holdsReference;
    ObjectRecordOptions options;
    options.skipFields = skipped.View();
    options.events = true;
    auto checked =
        EncodeObjectRecord(allocator, world.Objects(), world.Access(), object, references, options);
    if (holdsReference) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!checked) {
        return Result<void>::Failure(checked.Error());
    }

    SoftUseHooks hooks(uses);
    options.events = false;
    options.hooks = &hooks;
    auto encoded =
        EncodeObjectRecord(allocator, world.Objects(), world.Access(), object, references, options);
    if (!encoded) {
        return Result<void>::Failure(encoded.Error());
    }

    out = Move(encoded.Value());
    return Result<void>::Success();
}

// 저장물의 모양이다: 비었거나, 본문만 있는 평범한 prefab이거나, 그 밖이다.
enum class PrefabShape : uint8 {
    Empty,
    Plain,
    Composed
};

Result<PrefabShape> ReadShape(EditorPackageSet& packages, AssetId prefab,
                              AssetDiagnostic* failure) noexcept {
    ObjectHandle package;
    if (const EditorPackageInfo* info = packages.Find(prefab)) {
        package = info->package;
    } else {
        auto opened = packages.Open(prefab, nullptr, failure);
        if (!opened) {
            return Result<PrefabShape>::Failure(opened.Error());
        }

        package = opened.Value();
    }

    ObjectRegistry& registry = packages.Registry();
    auto representative = registry.FindChild(packages.Access(), package, StringView());
    if (!representative) {
        return Result<PrefabShape>::Failure(representative.Error());
    }

    auto borrowed = registry.Resolve<PrefabAsset>(packages.Access(), representative.Value());
    if (!borrowed) {
        return Result<PrefabShape>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<PrefabShape>::Failure(pointer.Error());
    }

    const PrefabAsset& asset = *pointer.Value();
    if (!asset.base.asset.IsNull() || !asset.nested.IsEmpty() || !asset.aliases.IsEmpty() ||
        !asset.pathAliases.IsEmpty()) {
        return Result<PrefabShape>::Success(PrefabShape::Composed);
    }

    return Result<PrefabShape>::Success(asset.objectCount == 0 ? PrefabShape::Empty
                                                               : PrefabShape::Plain);
}

// 연 prefab이 이 도구가 만든 모양인지 보고 이어받을 값을 읽는다.
Result<void> ReadOpened(Allocator& allocator, World& world, Span<const ObjectHandle> actors,
                        StoredBatch& out) noexcept {
    if (actors.Size() != 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ObjectHandle actor = actors[0];
    auto type = world.Objects().AcquireType(world.Access(), actor);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (type.Value().Schema().id != GeneratedType<LevelMeshBatchActor>::Id()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectHandle root;
    Array<ObjectHandle> components(allocator);
    auto read = world.With<LevelMeshBatchActor>(actor, [&](LevelMeshBatchActor& value) noexcept {
        root = value.RootComponent();
        out.sourceLevel = value.sourceLevel.asset;
        out.key = value.batchKey;
        return components.TryAppend(value.Components());
    });
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    constexpr StringView BatchOwnFields[] = {AttachParentField};
    String name(allocator);
    Array<uint8> unused(allocator);
    for (const ObjectHandle component : components) {
        if (component == root) {
            continue;
        }

        auto componentType = world.Objects().AcquireType(world.Access(), component);
        if (!componentType) {
            return Result<void>::Failure(componentType.Error());
        }

        if (auto named = world.Objects().GetName(world.Access(), component, name); !named) {
            return named;
        }

        if (componentType.Value().Schema().id !=
                GeneratedType<InstancedStaticMeshComponent>::Id() ||
            !name.View().StartsWith(BatchNamePrefix)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto encoded =
                EncodeStored(allocator, world, component, BatchOwnFields, unused, out.uses);
            !encoded) {
            return encoded;
        }
    }

    if (auto encoded = EncodeStored(allocator, world, actor, Span<const StringView>(ActorOwnFields),
                                    out.actorRecord, out.uses);
        !encoded) {
        return encoded;
    }

    if (auto encoded = EncodeStored(allocator, world, root, Span<const StringView>(RootOwnFields),
                                    out.rootRecord, out.uses);
        !encoded) {
        return encoded;
    }

    out.entity = world.GetEntityId(actor);
    out.exists = true;
    return Result<void>::Success();
}

// 컴포넌트의 부착 부모를 root로 둔다.
Result<void> AttachStaged(Allocator& allocator, ConstructionContext& context, const TypeLease& type,
                          ObjectHandle component, ObjectHandle root) noexcept {
    ArchiveWriter value(allocator);
    if (auto written = value.WriteU32(RootReference); !written) {
        return written;
    }

    const Guid path[] = {BatchFieldId(type.Schema(), AttachParentField)};
    auto unit =
        MakeUnitRecord(allocator, type, path, static_cast<uint32>(WireType::U32), value.View(), 0);
    if (!unit) {
        return Result<void>::Failure(unit.Error());
    }

    PartialRecordReferences references;
    references.resolve = [](uint32 wire, bool, void* user) noexcept {
        return wire == RootReference
                   ? Result<ObjectHandle>::Success(*static_cast<const ObjectHandle*>(user))
                   : Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
    };
    references.user = &root;
    return ApplyPartialRecord(allocator, context, component, unit.Value().record.View(),
                              references);
}

struct StagedBatch {
    explicit StagedBatch(Allocator& allocator) noexcept : components(allocator) {
    }

    ObjectHandle actor;
    Array<ObjectHandle> components;
};

// 공개 전 Actor와 컴포넌트를 만들고 값을 쓴다.
Result<void> StageBatch(Allocator& allocator, ConstructionContext& context,
                        const MeshBatchSet& batches, const StoredBatch& stored,
                        StagedBatch& out) noexcept {
    PartialRecordReferences none;
    none.resolve = &RejectWire;
    auto actor = context.Create<Actor>(GeneratedType<LevelMeshBatchActor>::Id());
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    out.actor = actor.Value();
    ObjectHandle declared[MaxClassSubobjects];
    auto made = context.CreateDeclaredSubobjects(out.actor,
                                                 Span<ObjectHandle>(declared, MaxClassSubobjects));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 클래스가 선언한 subobject는 root 하나다.
    if (made.Value() != 1) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const ObjectHandle root = declared[0];
    if (stored.exists) {
        auto carried =
            ApplyPartialRecord(allocator, context, out.actor, stored.actorRecord.View(), none);
        if (carried) {
            carried = ApplyPartialRecord(allocator, context, root, stored.rootRecord.View(), none);
        }

        if (!carried) {
            return carried;
        }
    }

    for (const MeshBatch& batch : batches.batches) {
        auto component = context.Create<Component>(
            GeneratedType<InstancedStaticMeshComponent>::Id(), out.actor, batch.name.View());
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        auto type = context.AcquireType(component.Value());
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        auto applied = ApplyBatchRecord(allocator, context, component.Value(), batch);
        if (applied) {
            applied = AttachStaged(allocator, context, type.Value(), component.Value(), root);
        }

        if (applied) {
            applied = context.AppendToSubobjectList(out.actor, component.Value());
        }

        if (applied) {
            applied = out.components.TryPushBack(component.Value());
        }

        if (!applied) {
            return applied;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ApplyBatchRecord(Allocator& allocator, ConstructionContext& context,
                              ObjectHandle staged, const MeshBatch& batch) noexcept {
    PartialRecordReferences none;
    none.resolve = &RejectWire;
    return ApplyPartialRecord(allocator, context, staged, batch.record.View(), none);
}

Result<void> FillBatchInstances(World& world, ObjectHandle component,
                                const MeshBatch& batch) noexcept {
    return world.With<InstancedStaticMeshComponent>(
        component, [&](InstancedStaticMeshComponent& value) noexcept -> Result<void> {
            if (auto sized = value.SetNumCustomDataFloats(batch.customFloats); !sized) {
                return sized;
            }

            if (auto added = value.AddInstances(batch.transforms.View()); !added) {
                return added;
            }

            if (batch.customFloats == 0) {
                return Result<void>::Success();
            }

            const auto last = static_cast<int32>(batch.transforms.Size()) - 1;
            return value.SetCustomDataRange(0, last, batch.customData.View());
        });
}

Result<void> ReadStoredBatch(Allocator& allocator, EditorPackageSet& packages,
                             EditorLevelWorld& world, AssetId prefab, StoredBatch& out,
                             AssetDiagnostic* failure) noexcept {
    out.exists = false;
    auto shape = ReadShape(packages, prefab, failure);
    if (!shape) {
        Log::Error(LogMeshBatch, "Prefab {Prefab} could not be read for batching: {Error}",
                   prefab.value, ErrorCodeName(shape.Error()));
        return Result<void>::Failure(shape.Error());
    }

    if (shape.Value() == PrefabShape::Empty) {
        return Result<void>::Success();
    }

    Result<void> read = Result<void>::Failure(ErrorCode::InvalidArgument);
    if (shape.Value() == PrefabShape::Plain) {
        PrefabEditSession session(allocator);
        PrefabEditOpenInput input;
        input.set = &packages;
        input.placements = &world.Placements();
        input.asset = prefab;
        input.level = world.Get().PersistentLevel();
        if (auto opened = OpenPrefabAssetForEditing(input, session, failure); !opened) {
            Log::Error(LogMeshBatch, "Prefab {Prefab} could not be opened for batching: {Error}",
                       prefab.value, ErrorCodeName(opened.Error()));
            return opened;
        }

        // 여는 동안 미룬 일을 마친 뒤 읽고, 새 Actor가 같은 노드 번호를 쓰도록 닫는다.
        auto settled = world.Get().Settle();
        if (settled) {
            read = ReadOpened(allocator, world.Get(), session.Actors(), out);
        }

        for (const ObjectHandle actor : session.Actors()) {
            if (settled) {
                settled = world.Get().DestroyActor(actor);
            }
        }

        if (settled) {
            settled = world.Get().Settle();
        }

        if (!settled) {
            Log::Error(LogMeshBatch, "Prefab {Prefab} could not be read and closed: {Error}",
                       prefab.value, ErrorCodeName(settled.Error()));
            return Result<void>::Failure(settled.Error());
        }
    }

    if (!read && read.Error() == ErrorCode::InvalidArgument) {
        Log::Error(LogMeshBatch,
                   "Prefab {Prefab} has content that the mesh batching tool did not make, so it is "
                   "not overwritten; batch into a new prefab",
                   prefab.value);
    }

    return read;
}

Result<void> BuildBatchActor(Allocator& allocator, World& world, const MeshBatchSet& batches,
                             const StoredBatch& stored, const Guid& entity, AssetId sourceLevel,
                             BuiltBatch& out) noexcept {
    out.actor = {};
    out.components.Clear();
    StagedBatch staged(allocator);
    RootRef<Object> held[1];
    {
        auto permit = world.BeginExternalCreation();
        if (!permit) {
            return Result<void>::Failure(permit.Error());
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return Result<void>::Failure(context.Error());
        }

        if (auto made = StageBatch(allocator, *context.Value(), batches, stored, staged); !made) {
            return made;
        }

        const ObjectHandle roots[] = {staged.actor};
        if (auto committed = context.Value()->Commit(roots, Span<RootRef<Object>>(held, 1));
            !committed) {
            return committed;
        }
    }

    ActorAdoptGroup group;
    group.actorCount = 1;
    ActorAdoptOptions options;
    options.list = ActorAdoptList::Placed;
    options.entityIds = Span<const Guid>(&entity, 1);
    options.groups = Span<const ActorAdoptGroup>(&group, 1);
    auto adopted = world.AdoptActors(held, options);
    if (!adopted) {
        return Result<void>::Failure(adopted.Error());
    }

    if (adopted.Value().failedGroups != 0) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    auto stamped =
        world.With<LevelMeshBatchActor>(staged.actor, [&](LevelMeshBatchActor& value) noexcept {
            value.batchKey = batches.key;
            return value.sourceLevel.TryAssign(sourceLevel, StringView());
        });
    for (usize index = 0; stamped && index < staged.components.Size(); ++index) {
        stamped = FillBatchInstances(world, staged.components[index], batches.batches[index]);
    }

    if (!stamped) {
        (void)world.DestroyActor(staged.actor);
        return Result<void>::Failure(stamped.Error());
    }

    out.actor = staged.actor;
    out.components = Move(staged.components);
    return Result<void>::Success();
}

} // namespace rocks::mesh_batch
