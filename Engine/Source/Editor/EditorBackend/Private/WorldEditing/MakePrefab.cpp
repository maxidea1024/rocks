#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorBackend/WorldEditing/MakePrefab.h>

#include "DeleteRecorded.h"
#include "DuplicateEntityIds.h"
#include "DuplicateInstances.h"
#include "EventReferenceFind.h"
#include "MakePrefabSelection.h"
#include "PlacedPrefabLookup.h"
#include "ReferenceMove.h"
#include "RootNodes.h"
#include "StructuralEntry.h"

#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/ActorFolders.h>
#include <EditorBackend/WorldEditing/PlacedPrefabListing.h>

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabSubsystem.h>
#include <PrefabEditor/PrefabEditing.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

using detail::DuplicateEntityIds;
using detail::DuplicateInstances;
using detail::MakePrefabSelection;
using detail::PlacedPrefabTarget;
using detail::ReferenceMove;
using detail::ReferenceMoveRefusal;
using detail::RootNode;
using detail::SubtreeRecord;

// 지울 Actor 하나의 Entity다.
struct OldEntity {
    ObjectHandle actor{};
    Guid local;
    Guid world;
};

// 만들기 한 번이 하는 일이다. Check, CreateAsset, ReplaceInLevel의 차례로 부른다.
class PrefabMaker {
public:
    PrefabMaker(EditorAssetSession& assets, TransactionHistory& history, World& world,
                const MakePrefabRequest& request, MakePrefabFailure& failure) noexcept
        : assets_(assets), history_(history), world_(world), request_(request), failure_(failure),
          allocator_(history.GetAllocator()), selection_(allocator_), doomed_(allocator_),
          entities_(allocator_), nodeGuids_(allocator_), saved_(allocator_),
          references_(history, world) {
    }

    PrefabMaker(const PrefabMaker&) = delete;
    PrefabMaker& operator=(const PrefabMaker&) = delete;

    // 묶을 것을 모으고 거부할 것을 모두 찾는다. 아무것도 바꾸지 않는다.
    Result<void> Check() noexcept;
    Result<void> CreateAsset() noexcept;
    Result<Guid> ReplaceInLevel() noexcept;

private:
    Result<void> Refuse(MakePrefabRefusal refusal, ObjectHandle object) noexcept {
        failure_.refusal = refusal;
        failure_.object = object;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> ListDoomed() noexcept;
    Result<void> ListEntities() noexcept;
    Result<void> CheckShapes() noexcept;
    Result<void> CheckInstances() noexcept;
    Result<void> CheckReferences() noexcept;
    Result<void> FindPivot() noexcept;
    Result<void> WritePackage(const AssetCreateInitArgs& args) noexcept;
    // 저장의 진단을 거부로 바꾼다.
    void NoteSaveFailure(const AssetDiagnostic& diagnostic, ErrorCode error) noexcept;
    Result<void> MoveIntoInstance(const Guid& key) noexcept;
    // 지울 객체와 새 인스턴스의 객체를 짝짓는다.
    Result<void> PairNodes(const Guid& key, Array<ObjectReplacement>& pairs,
                           DuplicateEntityIds& ids) noexcept;
    Result<void> KeepFolder(const Guid& key) noexcept;
    // 놓은 인스턴스를 기록하며 지워 레벨을 처음으로 돌린다.
    void UndoPlace(const Guid& key) noexcept;

    static Result<Guid> NodeGuid(ObjectHandle node, void* user) noexcept;
    static Result<void> FillInstance(PrefabInstanceId instance, const PrefabInstanceRecord& record,
                                     PrefabPlacementCaptureInput& input, void* user) noexcept;

    EditorAssetSession& assets_;
    TransactionHistory& history_;
    World& world_;
    const MakePrefabRequest& request_;
    MakePrefabFailure& failure_;
    Allocator& allocator_;
    MakePrefabSelection selection_;
    Array<RootNode> doomed_;
    Array<OldEntity> entities_;
    Guid levelInstance_;
    Vec3d pivot_ = Vec3d::Zero();
    // 더한 Component의 NodeGuid다. 저장이 두 번 인코딩하므로 같은 값을 준다.
    HashMap<ObjectHandle, Guid> nodeGuids_;
    Array<PrefabSavedNode> saved_;
    ReferenceMove references_;
};

Result<void> PrefabMaker::ListDoomed() noexcept {
    Array<ObjectHandle> nodes(allocator_);
    for (const ObjectHandle actor : selection_.actors) {
        if (auto listed = world_.CollectSubtree(actor, nodes); !listed) {
            return listed;
        }
    }

    const detail::PlacedPrefabServices services = detail::FindPlacedPrefabServices(world_);
    for (const PlacedPrefabTarget& target : selection_.instances) {
        auto listed = detail::AppendInstanceNodes(world_, *services.prefabs, target, nodes);
        if (!listed) {
            return listed;
        }
    }

    // 여기서는 안인지 밖인지만 보므로 번호가 모두 같다.
    for (const ObjectHandle node : nodes) {
        if (auto pushed = doomed_.TryPushBack(RootNode{node, 0}); !pushed) {
            return pushed;
        }
    }

    algo::Sort(doomed_.View(), [](const RootNode& left, const RootNode& right) noexcept {
        return ObjectHandleLess(left.handle, right.handle);
    });
    return Result<void>::Success();
}

Result<void> PrefabMaker::ListEntities() noexcept {
    auto instance = world_.GetLevelInstanceGuid(selection_.level);
    if (!instance) {
        return Result<void>::Failure(instance.Error());
    }

    levelInstance_ = instance.Value();
    for (const RootNode& node : doomed_) {
        if (!(world_.GetOwningActor(node.handle) == node.handle)) {
            continue;
        }

        auto local = world_.With<Actor>(
            node.handle, [](Actor& actor) noexcept { return actor.GetEntityGuid(); });
        if (!local) {
            return Result<void>::Failure(local.Error());
        }

        const OldEntity entity{node.handle, local.Value(), world_.GetEntityId(node.handle)};
        if (auto pushed = entities_.TryPushBack(entity); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabMaker::CheckShapes() noexcept {
    for (const ObjectHandle actor : selection_.actors) {
        auto root =
            world_.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        if (root.Value().IsNull()) {
            continue;
        }

        // 함께 드는 부모에 붙은 것은 상대 값을 그대로 저장하므로 World 자리를 나누지 않는다.
        auto parent = world_.With<SceneComponent>(
            root.Value(), [](SceneComponent& value) noexcept { return value.Parent(); });
        if (!parent) {
            return Result<void>::Failure(parent.Error());
        }

        if (detail::RootOf(doomed_.View(), parent.Value()) != detail::OutsideRoots) {
            continue;
        }

        auto placed = world_.With<SceneComponent>(
            root.Value(), [](SceneComponent& value) noexcept { return value.TryWorldTransform(); });
        if (!placed) {
            return placed.Error() == ErrorCode::Unsupported
                       ? Refuse(MakePrefabRefusal::Shear, actor)
                       : Result<void>::Failure(placed.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabMaker::CheckInstances() noexcept {
    if (selection_.instances.IsEmpty()) {
        return Result<void>::Success();
    }

    const detail::PlacedPrefabServices services = detail::FindPlacedPrefabServices(world_);
    PrefabPlacementSync* sync = PrefabPlacementSync::Find(*services.placements);
    if (sync == nullptr) {
        failure_.placed = PlacedPrefabRefusal::NoService;
        return Refuse(MakePrefabRefusal::Instance, ObjectHandle{});
    }

    DuplicateInstances captured(allocator_, world_);
    PlacedPrefabFailure failure;
    auto made = captured.Capture(*sync, services, selection_.instances.View(), &failure,
                                 "nested in a new prefab");
    if (made || failure.refusal == PlacedPrefabRefusal::None) {
        return made;
    }

    failure_.placed = failure.refusal;
    Array<ObjectHandle> actors(allocator_);
    (void)AppendPlacedActors(world_, selection_.instances[failure.index].key, actors);
    return Refuse(MakePrefabRefusal::Instance, actors.IsEmpty() ? ObjectHandle{} : actors[0]);
}

Result<void> PrefabMaker::CheckReferences() noexcept {
    auto event = detail::FindEventInto(world_, doomed_.View(), allocator_);
    if (!event) {
        return Result<void>::Failure(event.Error());
    }

    if (!event.Value().IsNull()) {
        return Refuse(MakePrefabRefusal::FixedReference, event.Value());
    }

    // 새 ID는 아직 없으므로 같은 값으로 옮길 수 있는지만 본다.
    DuplicateEntityIds same(allocator_);
    for (const OldEntity& entity : entities_) {
        auto added =
            same.Add(selection_.level, levelInstance_, entity.local, entity.local, entity.world);
        if (!added) {
            return added;
        }
    }

    auto movable = references_.Check(doomed_.View(), same);
    switch (references_.Refusal()) {
    case ReferenceMoveRefusal::None:
        return movable;
    case ReferenceMoveRefusal::ReadOnlyLevel:
        return Refuse(MakePrefabRefusal::ReadOnlyLevel, references_.Blocked());
    case ReferenceMoveRefusal::FixedReference:
        return Refuse(MakePrefabRefusal::FixedReference, references_.Blocked());
    }

    return movable;
}

Result<void> PrefabMaker::FindPivot() noexcept {
    Array<ObjectHandle> actors(allocator_);
    for (const OldEntity& entity : entities_) {
        if (auto pushed = actors.TryPushBack(entity.actor); !pushed) {
            return pushed;
        }
    }

    auto pivot =
        FindPrefabPivot(world_, actors.View(), request_.pivot, request_.pivotActor, allocator_);
    if (!pivot) {
        return Result<void>::Failure(pivot.Error());
    }

    pivot_ = pivot.Value();
    return Result<void>::Success();
}

Result<void> PrefabMaker::Check() noexcept {
    if (auto collected =
            detail::CollectMakePrefabSelection(world_, request_.actors, selection_, failure_);
        !collected) {
        return collected;
    }

    PackageDirtyState state;
    if (history_.FindPackageState(selection_.level, state) && state.readOnly) {
        return Refuse(MakePrefabRefusal::ReadOnlyLevel,
                      selection_.actors.IsEmpty() ? ObjectHandle{} : selection_.actors[0]);
    }

    if (auto listed = ListDoomed(); !listed) {
        return listed;
    }

    if (auto listed = ListEntities(); !listed) {
        return listed;
    }

    if (auto checked = CheckShapes(); !checked) {
        return checked;
    }

    if (auto checked = CheckInstances(); !checked) {
        return checked;
    }

    if (auto checked = CheckReferences(); !checked) {
        return checked;
    }

    return FindPivot();
}

Result<Guid> PrefabMaker::NodeGuid(ObjectHandle node, void* user) noexcept {
    auto& self = *static_cast<PrefabMaker*>(user);
    if (const Guid* known = self.nodeGuids_.Find(node); known != nullptr) {
        return Result<Guid>::Success(*known);
    }

    auto fresh = TryNewGuid();
    if (!fresh) {
        return fresh;
    }

    if (auto added = self.nodeGuids_.Insert(node, fresh.Value()); !added) {
        return Result<Guid>::Failure(added.Error());
    }

    return fresh;
}

Result<void> PrefabMaker::FillInstance(PrefabInstanceId instance,
                                       const PrefabInstanceRecord& record,
                                       PrefabPlacementCaptureInput& input, void* user) noexcept {
    return static_cast<PrefabPlacementSync*>(user)->FillCaptureInput(instance, record, input);
}

Result<void> PrefabMaker::WritePackage(const AssetCreateInitArgs& args) noexcept {
    const detail::PlacedPrefabServices services = detail::FindPlacedPrefabServices(world_);
    Array<PrefabInstanceId> nested(allocator_);
    for (const PlacedPrefabTarget& target : selection_.instances) {
        if (auto pushed = nested.TryPushBack(services.prefabs->FindInstanceByGuid(target.key));
            !pushed) {
            return pushed;
        }
    }

    PrefabSaveInput input;
    input.roots = selection_.actors.View();
    input.guids.nodeGuid = &PrefabMaker::NodeGuid;
    input.guids.user = this;
    input.prefabs = services.prefabs;
    input.nested = nested.View();
    if (!nested.IsEmpty()) {
        input.inputs.fill = &PrefabMaker::FillInstance;
        input.inputs.user = PrefabPlacementSync::Find(*services.placements);
    }

    input.space = PrefabSaveSpace{pivot_};
    input.savedNodes = &saved_;
    AssetDiagnostic diagnostic;
    AssetDiagnostic* const failure = args.failure != nullptr ? args.failure : &diagnostic;
    auto written =
        WritePrefabPackage(allocator_, args.packages, world_, input, args.asset, failure);
    if (!written) {
        NoteSaveFailure(*failure, written.Error());
        return Result<void>::Failure(written.Error());
    }

    return Result<void>::Success();
}

void PrefabMaker::NoteSaveFailure(const AssetDiagnostic& diagnostic, ErrorCode error) noexcept {
    switch (diagnostic.code) {
    case AssetDiagnosticCode::PrefabExternalReference:
        failure_.refusal = MakePrefabRefusal::OutsideReference;
        break;
    case AssetDiagnosticCode::PrefabTransformShear:
        failure_.refusal = MakePrefabRefusal::Shear;
        break;
    case AssetDiagnosticCode::PrefabUnsaveableNode:
        // native 편집 데이터만 Unsupported로 온다(SavePrefab의 오류).
        failure_.refusal = error == ErrorCode::Unsupported ? MakePrefabRefusal::NativeData
                                                           : MakePrefabRefusal::Unsaveable;
        break;
    default:
        break;
    }
}

Result<void> PrefabMaker::CreateAsset() noexcept {
    const auto init = AssetCreateInitializer::CreateLambda(
        [this](const AssetCreateInitArgs& args) noexcept { return WritePackage(args); });
    AssetOperationReport report(allocator_);
    auto created = assets_.CreateAsset(request_.path, ObjectTypeIdOf<PrefabAsset>(), init, report,
                                       AssetNameChoice::Exact);
    if (!created) {
        return Result<void>::Failure(
            failure_.refusal == MakePrefabRefusal::None ? created.Error() : ErrorCode::Unsupported);
    }

    failure_.asset = report.id;
    return Result<void>::Success();
}

Result<void> PrefabMaker::PairNodes(const Guid& key, Array<ObjectReplacement>& pairs,
                                    DuplicateEntityIds& ids) noexcept {
    const detail::PlacedPrefabServices services = detail::FindPlacedPrefabServices(world_);
    const PrefabInstanceId instance = services.prefabs->FindInstanceByGuid(key);
    HashMap<ObjectHandle, ObjectHandle> made(allocator_);
    for (const PrefabSavedNode& node : saved_) {
        auto found = FindPrefabNode(*services.prefabs, instance, node.address);
        if (!found) {
            // 짝이 없는 객체로 가는 참조는 지우기가 끊는다.
            if (found.Error() == ErrorCode::NotFound) {
                continue;
            }

            return Result<void>::Failure(found.Error());
        }

        if (auto pushed = pairs.TryPushBack(ObjectReplacement{node.object, found.Value()});
            !pushed) {
            return pushed;
        }

        if (auto added = made.Insert(node.object, found.Value()); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (const OldEntity& entity : entities_) {
        const ObjectHandle* fresh = made.Find(entity.actor);
        if (fresh == nullptr) {
            continue;
        }

        auto local =
            world_.With<Actor>(*fresh, [](Actor& actor) noexcept { return actor.GetEntityGuid(); });
        if (!local) {
            return Result<void>::Failure(local.Error());
        }

        auto added =
            ids.Add(selection_.level, levelInstance_, entity.local, local.Value(), entity.world);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabMaker::KeepFolder(const Guid& key) noexcept {
    Optional<Guid> common;
    const auto see = [&common](const Guid& folder) noexcept {
        common = !common || *common == folder ? folder : Guid{};
    };
    for (const ObjectHandle actor : selection_.actors) {
        see(ActorFolders::FolderOf(world_, actor));
    }

    const detail::PlacedPrefabServices services = detail::FindPlacedPrefabServices(world_);
    for (const PlacedPrefabTarget& target : selection_.instances) {
        const PrefabInstanceRecord* record =
            services.prefabs->FindInstance(services.prefabs->FindInstanceByGuid(target.key));
        if (record != nullptr) {
            see(record->folderId);
        }
    }

    if (!common || *common == Guid{}) {
        return Result<void>::Success();
    }

    const Guid folder = *common;
    return SetPlacedPrefabFolderRecorded(history_, world_, Span<const Guid>(&key, 1),
                                         Span<const Guid>(&folder, 1));
}

Result<void> PrefabMaker::MoveIntoInstance(const Guid& key) noexcept {
    if (auto kept = KeepFolder(key); !kept) {
        return kept;
    }

    Array<ObjectReplacement> pairs(allocator_);
    DuplicateEntityIds ids(allocator_);
    if (auto paired = PairNodes(key, pairs, ids); !paired) {
        return paired;
    }

    if (auto moved = references_.Move(doomed_.View(), pairs.View(), ids); !moved) {
        return moved;
    }

    auto deleted = detail::DeleteRecorded(history_, world_, selection_.actors.View(),
                                          SubtreeRecord::Roots::Actor, selection_.instances.View());
    if (!deleted) {
        if (auto reverted = references_.Revert(); !reverted) {
            Log::Error(LogEditorBackend,
                       "References moved to a new prefab instance could not be restored ({Error})",
                       ErrorCodeName(reverted.Error()));
        }
    }

    return deleted;
}

void PrefabMaker::UndoPlace(const Guid& key) noexcept {
    auto removed = RemovePlacedPrefabsRecorded(history_, world_, Span<const Guid>(&key, 1));
    if (!removed) {
        Log::Error(LogEditorBackend,
                   "The instance of a new prefab could not be removed after a failed edit "
                   "({Error}); cancel the transaction to restore the level",
                   ErrorCodeName(removed.Error()));
    }
}

Result<Guid> PrefabMaker::ReplaceInLevel() noexcept {
    PrefabPlace place;
    place.prefab = failure_.asset;
    place.transform.translation = pivot_;
    Guid key;
    PlacedPrefabFailure placeFailure;
    auto placed =
        PlacePrefabsRecorded(history_, world_, selection_.level, Span<const PrefabPlace>(&place, 1),
                             Span<Guid>(&key, 1), &placeFailure);
    if (!placed) {
        if (placeFailure.refusal != PlacedPrefabRefusal::None) {
            failure_.refusal = MakePrefabRefusal::Instance;
            failure_.placed = placeFailure.refusal;
        }

        return Result<Guid>::Failure(placed.Error());
    }

    if (auto moved = MoveIntoInstance(key); !moved) {
        UndoPlace(key);
        return Result<Guid>::Failure(moved.Error());
    }

    return Result<Guid>::Success(key);
}

} // namespace

Result<Guid> MakePrefabFromActorsRecorded(EditorAssetSession& assets, TransactionHistory& history,
                                          World& world, const MakePrefabRequest& request,
                                          MakePrefabFailure* failure) noexcept {
    MakePrefabFailure unused;
    MakePrefabFailure& out = failure != nullptr ? *failure : unused;
    out = MakePrefabFailure{};
    auto entered = detail::EnterStructural(history, world);
    if (!entered) {
        return Result<Guid>::Failure(entered.Error());
    }

    if (!entered.Value()) {
        // 기록 없이 하면 고른 Actor를 되찾을 길이 없다.
        Log::Warning(LogEditorBackend,
                     "A prefab is made from level actors only inside an open transaction");
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    if (!detail::FindPlacedPrefabServices(world).IsValid()) {
        out.refusal = MakePrefabRefusal::Instance;
        out.placed = PlacedPrefabRefusal::NoService;
        return Result<Guid>::Failure(ErrorCode::Unsupported);
    }

    PrefabMaker maker(assets, history, world, request, out);
    if (auto checked = maker.Check(); !checked) {
        return Result<Guid>::Failure(checked.Error());
    }

    if (auto created = maker.CreateAsset(); !created) {
        return Result<Guid>::Failure(created.Error());
    }

    return maker.ReplaceInLevel();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
