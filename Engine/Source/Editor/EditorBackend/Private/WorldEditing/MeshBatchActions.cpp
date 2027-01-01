#include <EditorBackend/WorldEditing/MeshBatchActions.h>

#include "../Commands/CommandValidation.h"
#include "SubtreeRecord.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <LevelMeshBatching/LevelMeshBatchContents.h>
#include <Object/ConstructionContext.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

namespace rocks::editor {

namespace {

constexpr StringView BatchKeyFieldName = "batchKey";

// 다시 묶을 Actor에서 읽은 값이다.
struct MeshBatchActorState {
    ObjectHandle root;
    AssetId source;
    AssetId level;
    Guid key;
};

// 거부 이유를 남기고 InvalidTarget으로 채운다.
void RejectMeshBatchActor(CommandResult& result, World& world, ObjectHandle actor,
                          StringView reason) noexcept {
    Log::Warning(LogEditorBackend, "Actor {Actor} cannot be batched again: {Reason}",
                 world.GetEntityId(actor), reason);
    Reject(result, CommandIssue::InvalidTarget, 0, ErrorCode::InvalidArgument);
}

// actor가 다시 묶을 수 있는 Actor인지 보고 값을 읽는다. 거짓이면 result를 채웠다.
bool ReadMeshBatchActor(World& world, ObjectHandle actor, MeshBatchActorState& out,
                        CommandResult& result) noexcept {
    auto type = world.Objects().AcquireType(world.Access(), actor);
    auto origin = world.Objects().GetOrigin(world.Access(), actor);
    if (!type || !origin) {
        Reject(result, CommandIssue::StaleTarget, 0, !type ? type.Error() : origin.Error());
        return false;
    }

    if (!type.Value().IsNativeA(NativeTypeKey<LevelMeshBatchActor>())) {
        RejectMeshBatchActor(result, world, actor, "it is not a mesh batch actor");
        return false;
    }

    if (origin.Value() == ObjectOrigin::PrefabNode || IsPlacedPrefabObject(world, actor)) {
        RejectMeshBatchActor(result, world, actor,
                             "it belongs to a prefab; batch the prefab again instead");
        return false;
    }

    auto read = world.With<LevelMeshBatchActor>(actor, [&](LevelMeshBatchActor& value) noexcept {
        out.root = value.RootComponent();
        out.source = value.sourceLevel.asset;
        out.key = value.batchKey;
    });
    if (!read) {
        Fail(result, read.Error());
        return false;
    }

    auto mobility = world.With<SceneComponent>(
        out.root, [](SceneComponent& value) noexcept { return value.Mobility(); });
    if (!mobility || mobility.Value() != ComponentMobility::Static) {
        RejectMeshBatchActor(result, world, actor, "its root is not static");
        return false;
    }

    // 저장한 적 없는 레벨에는 id가 없다. 그런 레벨을 담은 원본도 없다.
    auto level = world.GetActorLevel(actor);
    if (level) {
        if (auto asset = world.GetLevelAsset(level.Value()); asset) {
            out.level = asset.Value();
        }
    }

    return true;
}

// 구운 컴포넌트를 모두 지운다. header는 열린 범위의 것이다.
CommandResult DestroyBakedComponents(const ComponentEditTarget& target, const CommandHeader& header,
                                     ObjectHandle actor) noexcept {
    World& world = *target.world;
    CommandResult result = StartResult(header);
    Array<ObjectHandle> components(*target.allocator);
    auto listed = world.With<Actor>(
        actor, [&](Actor& value) noexcept { return components.TryAppend(value.Components()); });
    Array<ObjectHandle> baked(*target.allocator);
    for (usize index = 0; listed && index < components.Size(); ++index) {
        const ObjectHandle component = components[index];
        if (component.IsNull() || world.IsPendingDestroy(component)) {
            continue;
        }

        auto isBaked = IsBakedMeshBatchComponent(*target.allocator, world, component);
        if (!isBaked) {
            listed = Result<void>::Failure(isBaked.Error());
        } else if (isBaked.Value()) {
            listed = baked.TryPushBack(component);
        }
    }

    if (!listed) {
        Fail(result, listed.Error());
        return result;
    }

    return baked.IsEmpty() ? result : target.structure->DestroyObjects(header, baked.View());
}

// 공개 전 컴포넌트 하나를 채우는 데 쓰는 값이다.
struct MeshBatchStage {
    const LevelMeshBatchContents& contents;
    usize index = 0;

    static Result<void> Prepare(ConstructionContext& context, ObjectHandle staged,
                                void* user) noexcept {
        const auto& self = *static_cast<const MeshBatchStage*>(user);
        return self.contents.Stage(context, staged, self.index);
    }
};

// 묶음 컴포넌트를 모두 만들어 root에 붙이고 인스턴스를 넣는다.
Result<void> AddBakedComponents(TransactionHistory& history, World& world, ObjectHandle actor,
                                ObjectHandle root,
                                const LevelMeshBatchContents& contents) noexcept {
    for (usize index = 0; index < contents.Count(); ++index) {
        MeshBatchStage stage{contents, index};
        ComponentCreateOptions options;
        options.name = contents.Name(index);
        options.prepare = &MeshBatchStage::Prepare;
        options.user = &stage;
        auto added = AddComponentRecorded(
            history, world, actor, GeneratedType<InstancedStaticMeshComponent>::Id(), options);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto attached = AttachRecorded(history, world, added.Value(), root,
                                           AttachmentRules::KeepRelativeTransform());
            !attached) {
            return attached;
        }

        // 생성 기록은 undo가 컴포넌트를 없애기 직전에 값을 찍으므로 따로 기록하지 않는다.
        if (auto filled = contents.Fill(world, added.Value(), index); !filled) {
            return filled;
        }
    }

    return Result<void>::Success();
}

struct BatchKeyWrite {
    World& world;
    Guid key;

    static EditWrite Write(void* user, ObjectHandle object, uint32) noexcept {
        const auto& self = *static_cast<const BatchKeyWrite*>(user);
        return WrittenOf(self.world.With<LevelMeshBatchActor>(
            object, [&](LevelMeshBatchActor& value) noexcept { value.batchKey = self.key; }));
    }
};

// 묶음 내용의 key를 쓴다. 편집 화면에서는 읽기 전용인 필드라 명령(SetProperty)으로는 쓸 수 없다.
Result<void> WriteBatchKey(World& world, ObjectHandle actor, const Guid& key) noexcept {
    ObjectRegistry& registry = world.Objects();
    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(registry, world.Access(), actor, BatchKeyFieldName, path);
        !parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    const EditItem items[] = {{.path = path.View(), .kind = EditChangeKind::Committed}};
    const EditRequest request{
        .objects = Span<const ObjectHandle>(&actor, 1), .items = items, .origin = EditOrigin::Tool};
    BatchKeyWrite write{world, key};
    auto edited = EditObjects(registry, world.Access(), request, &BatchKeyWrite::Write, &write);
    if (!edited) {
        return Result<void>::Failure(edited.Error());
    }

    return edited.Value().written == 1 ? Result<void>::Success()
                                       : Result<void>::Failure(edited.Value().firstError);
}

// 만들다 만 컴포넌트가 이름을 쥐고 있으면 같은 이름의 옛 컴포넌트를 되살릴 수 없다. 취소하기 전에
// 회수한다.
void ReleaseUnfinishedNames(World& world) noexcept {
    if (auto settled = world.Settle(); !settled) {
        Log::Warning(LogEditorBackend, "An unfinished mesh batch could not be cleaned up ({Error})",
                     ErrorCodeName(settled.Error()));
    }

    detail::CollectNow(world, "Cancelling a mesh batch rebuild");
}

} // namespace

CommandResult MeshBatchActions::Rebuild(const ComponentEditTarget& target, uint64 revision,
                                        ObjectHandle actor, const MeshBatchRebuildInput& input,
                                        MeshBatchReport& out, AssetDiagnostic* failure) noexcept {
    CommandHeader header;
    header.expectedRevision = revision;
    CommandResult result = StartResult(header);
    if (!target.IsValid()) {
        Reject(result, CommandIssue::UnknownDocument);
        return result;
    }

    EditDocument& document = *target.document;
    header.document = document.Id();
    result.revision = document.Revision();
    if (input.packages == nullptr || input.names == nullptr) {
        Reject(result, CommandIssue::InvalidValue, NoTargetIndex, ErrorCode::InvalidArgument);
        return result;
    }

    World& world = *target.world;
    if (actor.IsNull() || !world.HasActor(actor) || world.IsPendingDestroy(actor)) {
        Reject(result, CommandIssue::StaleTarget, 0);
        return result;
    }

    if (document.IsReadOnly()) {
        Reject(result, CommandIssue::ReadOnly);
        return result;
    }

    MeshBatchActorState state;
    if (!CheckTargets(document, world.Objects(), world.Access(),
                      Span<const ObjectHandle>(&actor, 1), result) ||
        CheckRevision(header, document, result) ||
        !ReadMeshBatchActor(world, actor, state, result)) {
        return result;
    }

    LevelMeshBatchSource source;
    source.sourceLevel = state.source;
    source.containingLevel = state.level;
    source.types = &world.Objects().Types();
    source.names = input.names;
    source.settings = input.settings;
    source.context = input.context;
    LevelMeshBatchContents contents(*target.allocator);
    if (auto read =
            ReadLevelMeshBatch(*target.allocator, *input.packages, source, contents, out, failure);
        !read) {
        Fail(result, read.Error());
        return result;
    }

    if (!input.force && contents.Key() == state.key) {
        out.isUpToDate = true;
        return result;
    }

    CommandResult last = target.commands->BeginTransaction(header, RebuildTitle);
    if (!last.IsSuccess()) {
        return last;
    }

    const uint64 transactionId = last.transactionId;
    CommandHeader inner;
    inner.document = header.document;
    inner.transactionId = transactionId;
    last = DestroyBakedComponents(target, inner, actor);
    if (last.IsSuccess()) {
        TransactionHistory& history = document.History();
        auto rebuilt = AddBakedComponents(history, world, actor, state.root, contents);
        if (rebuilt) {
            rebuilt = WriteBatchKey(world, actor, contents.Key());
        }

        if (!rebuilt) {
            Log::Error(LogEditorBackend,
                       "Mesh batch actor {Actor} could not be rebuilt ({Error}); its previous "
                       "meshes are restored",
                       world.GetEntityId(actor), ErrorCodeName(rebuilt.Error()));
            Fail(last, rebuilt.Error());
            ReleaseUnfinishedNames(world);
        }
    }

    last = FinishCommandScope(*target.commands, header.document, transactionId, last,
                              "rebuild a mesh batch");
    if (last.IsSuccess()) {
        Log::Info(LogEditorBackend,
                  "Rebuilt mesh batch actor {Actor}: {Instances} instances in {Batches} batches",
                  world.GetEntityId(actor), out.instances, out.batches);
    }

    return last;
}

} // namespace rocks::editor
