#include <PrefabEditor/PrefabUnpack.h>

#include "PrefabUnpackCore.h"

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectRegistry.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabSpawn.h>
#include <World/Actor.generated.h>

// 프리팹 편집 세션의 중첩 인스턴스 풀기와 그 undo다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md
// 16.32.6절 U13·U15). 레벨 풀기와 같은 핵심(모으기 → 떼기 → 출처 → 굽기)에 풀린 노드의 새 본문
// NodeGuid, 세션 자리·Actor·대응표 갱신과 주소 별칭을 더한다.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabSessionUnpack{"Prefab.Unpack"};

template <class T>
Result<T> SessionUnpackFail(AssetDiagnostic* failure, ErrorCode error, AssetId asset,
                            AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
    if (failure != nullptr && failure->error == ErrorCode::None) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
    }

    return Result<T>::Failure(error);
}

// 풀린 노드 하나다: 옛 주소 ([N] ++ archetype.Paths()[path].path, old)와 새 본문 NodeGuid.
struct SessionUnpackNode {
    ObjectHandle handle;
    uint32 path = 0;
    Guid old;
    Guid fresh;
    // 대응표에 넣는 노드다(Actor는 entityGuid, 선언 subobject는 소유 노드에서 파생 — 넣지 않는다).
    bool mapped = false;
};

void ClearSessionUnpackState(PrefabSessionUnpackState& state) noexcept {
    state.core.detached = PrefabDetachedInstance{};
    state.core.origins.Clear();
    state.core.anchors.Clear();
    state.core.subtree.Clear();
    state.nestedIndex = 0;
    state.actors.Clear();
    state.nodes.Clear();
    state.aliasesBefore = 0;
    state.aliasesAfter = 0;
}

// owner 타입의 선언 subobject 가운데 소유 필드 실효 이름(도구 이름, 없으면 C++ 이름 — graph와 같은
// 판정)이 child의 이름인 것의 id다. 없으면 빈 Guid다.
Result<Guid> SessionSubobjectId(Allocator& allocator, World& world, ObjectHandle owner,
                                ObjectHandle child) noexcept {
    ObjectRegistry& objects = world.Objects();
    const ObjectAccessContext access = world.Access();
    auto type = objects.AcquireType(access, owner);
    if (!type) {
        return Result<Guid>::Failure(type.Error());
    }

    String name(allocator);
    if (auto named = objects.GetName(access, child, name); !named) {
        return Result<Guid>::Failure(named.Error());
    }

    const TypeSchema& schema = type.Value().Schema();
    for (const SubobjectSchema& declared : schema.subobjects) {
        for (const FieldSchema& field : schema.fields) {
            if (!(field.id == declared.id)) {
                continue;
            }

            const Span<const char> fieldName = EffectiveToolName(field);
            if (StringView(fieldName.Data(), fieldName.Size()) == name.View()) {
                return Result<Guid>::Success(declared.id);
            }
        }
    }

    return Result<Guid>::Success(Guid{});
}

} // namespace

struct PrefabSessionUnpackAccess {
    static Result<void> Unpack(PrefabLevelPlacements& placements, PrefabEditSession& session,
                               PrefabInstanceId nested, PrefabSessionUnpackResult& out,
                               AssetDiagnostic* failure) noexcept {
        PrefabSessionUnpackState& state = out.before;
        ClearSessionUnpackState(state);
        out.actors = 0;
        out.objects = 0;
        out.bakedAnchors = 0;
        out.droppedUnapplied = 0;
        out.aliases = 0;
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
        }

        const AssetId asset = session.asset_;
        // --- 1. 검사(세션 원소 — variant 세션은 Nested()가 빈다) ---
        usize index = session.nested_.Size();
        for (usize at = 0; nested.IsValid() && at < session.nested_.Size(); ++at) {
            if (session.nested_[at] == nested) {
                index = at;
                break;
            }
        }

        if (index == session.nested_.Size()) {
            Log::Error(LogPrefabSessionUnpack,
                       "Prefab {Prefab} session unpack got an instance that is not a nested "
                       "instance of the session",
                       asset.value);
            return SessionUnpackFail<void>(failure, ErrorCode::InvalidArgument, asset);
        }

        if (auto checked = prefab_editor_detail::CheckPrefabUnpackWorld(placements); !checked) {
            return SessionUnpackFail<void>(failure, checked.Error(), asset);
        }

        PrefabWorld& prefabs = placements.Prefabs();
        World& world = prefabs.GetWorld();
        ObjectRegistry& objects = world.Objects();
        const ObjectAccessContext access = world.Access();
        Allocator& allocator = prefabs.GetAllocator();
        const PrefabInstanceRecord* record = prefabs.FindInstance(nested);
        if (record == nullptr) {
            return SessionUnpackFail<void>(failure, ErrorCode::StaleHandle, asset);
        }

        const Guid instanceGuid = record->instanceGuid;
        // 떼기 뒤에도 원형을 쥔다(뗀 항목도 쥐지만 이 함수 안 수명을 분명히 한다).
        const SharedPtr<const PrefabArchetype> held = record->archetype;
        const PrefabArchetype& archetype = *held;
        auto fail = [&](ErrorCode error,
                        AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
            ClearSessionUnpackState(state);
            return SessionUnpackFail<void>(failure, error, asset, code);
        };
        // --- 2. 모은다(바꾸지 않는다) ---
        Array<ObjectHandle> live(allocator);
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        if (auto collected = prefab_editor_detail::CollectPrefabUnpack(world, *record, nested, live,
                                                                       state.core, code);
            !collected) {
            return fail(collected.Error(), code);
        }

        // --- 2b. 새 본문 NodeGuid(U13)와 별칭(U15) — 바꾸기 전에 모두 계산하고 용량을 잡는다 ---
        const Span<const ObjectHandle> subtree = state.core.subtree.View();
        HashSet<ObjectHandle> tree(allocator);
        HashSet<ObjectHandle> actors(allocator);
        HashMap<ObjectHandle, uint32> byHandle(allocator);
        HashMap<ObjectHandle, uint32> archetypeSubobjects(allocator);
        Array<SessionUnpackNode> nodes(allocator);
        Array<Guid> archetypeFresh(allocator);
        if (!tree.Reserve(subtree.Size()) || !actors.Reserve(live.Size()) ||
            !byHandle.Reserve(subtree.Size()) || !archetypeSubobjects.Reserve(subtree.Size()) ||
            !nodes.TryReserve(subtree.Size()) || !archetypeFresh.TryResize(archetype.NodeCount())) {
            return fail(ErrorCode::OutOfMemory);
        }

        for (const ObjectHandle object : subtree) {
            (void)tree.Add(object);
        }

        for (const ObjectHandle actor : live) {
            (void)actors.Add(actor);
        }

        auto entityOf = [&](ObjectHandle actor) noexcept {
            return world.With<Actor>(actor,
                                     [](Actor& value) noexcept { return value.GetEntityGuid(); });
        };
        // Actor면 새 NodeGuid는 entityGuid(= derived — 세션 본문 Actor 규칙)다.
        auto addNode = [&](ObjectHandle handle, uint32 path, const Guid& old, const Guid& derived,
                           bool subobject) noexcept -> Result<Guid> {
            SessionUnpackNode node;
            node.handle = handle;
            node.path = path;
            node.old = old;
            node.fresh = derived;
            node.mapped = !subobject;
            if (!subobject && actors.Contains(handle)) {
                auto entity = entityOf(handle);
                if (!entity) {
                    return Result<Guid>::Failure(entity.Error());
                }

                // 세션 중첩 Actor의 entityGuid는 파생값이다 — 다르면 다른 인스턴스의 옛 주소
                // Entity가 이어지지 않으므로 거부한다.
                if (!(entity.Value() == derived)) {
                    Log::Error(LogPrefabSessionUnpack,
                               "Prefab {Prefab} session unpack of nested instance {Instance} "
                               "found an actor whose entity {Entity} is not the derived entity "
                               "{Derived}",
                               asset.value, instanceGuid, entity.Value(), derived);
                    return Result<Guid>::Failure(ErrorCode::InvalidArgument);
                }

                node.mapped = false;
            }

            if (!nodes.TryPushBack(node) ||
                !byHandle.Insert(handle, static_cast<uint32>(nodes.Size() - 1))) {
                return Result<Guid>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<Guid>::Success(node.fresh);
        };
        // 원형 노드(선언 subobject는 소유 노드를 안 뒤에 — 아래).
        const Span<const PrefabNodeInfo> info = archetype.NodeInfo();
        for (uint32 node = 0; node < archetype.NodeCount() && node < record->nodes.Size(); ++node) {
            const ObjectHandle handle = record->nodes[node];
            if (handle.IsNull() || !tree.Contains(handle)) {
                continue;
            }

            if (info[node].kind == PrefabNodeKind::ClassSubobject) {
                if (!archetypeSubobjects.Insert(handle, node)) {
                    return fail(ErrorCode::OutOfMemory);
                }

                continue;
            }

            auto added = addNode(handle, archetype.NodePaths()[node], info[node].node,
                                 PrefabInstanceEntity(instanceGuid, record->entityFrame.View(),
                                                      archetype.NodeEntity(node)),
                                 false);
            if (!added) {
                return fail(added.Error());
            }

            archetypeFresh[node] = added.Value();
        }

        // 집합의 추가 Object 노드 G(원형 안 주소 ([N], G) — 빈 경로 번호 0).
        const PrefabOverrideSet& set = record->overrides;
        for (usize added = 0; added < record->added.Size() && added < set.added.Size(); ++added) {
            const ObjectHandle handle = record->added[added].handle;
            if (set.added[added].kind != PrefabAddedNodeKind::Object || handle.IsNull() ||
                !tree.Contains(handle) || byHandle.Contains(handle)) {
                continue;
            }

            const Guid node = record->added[added].node;
            if (auto made = addNode(
                    handle, 0, node,
                    PrefabInstanceEntity(instanceGuid, record->entityFrame.View(), node), false);
                !made) {
                return fail(made.Error());
            }
        }

        // 선언 subobject: 소유 노드의 옛·새 NodeGuid에서 파생한다(부분 트리는 Outer가 먼저다).
        for (const ObjectHandle handle : subtree) {
            if (byHandle.Contains(handle)) {
                continue;
            }

            auto origin = objects.GetOrigin(access, handle);
            if (!origin) {
                return fail(origin.Error());
            }

            if (origin.Value() != ObjectOrigin::ClassSubobject) {
                continue;
            }

            auto outer = objects.GetOuter(access, handle);
            if (!outer) {
                return fail(outer.Error());
            }

            const uint32* owner = byHandle.Find(outer.Value());
            if (owner == nullptr) {
                // 소유 노드가 풀린 노드가 아니다(세션에서 더한 객체 — 옛 주소가 없다).
                continue;
            }

            const SessionUnpackNode ownerNode = nodes[*owner];
            Guid id;
            Guid old;
            const uint32* local = archetypeSubobjects.Find(handle);
            if (local != nullptr) {
                id = info[*local].subobject;
                old = info[*local].node;
            } else {
                auto found = SessionSubobjectId(allocator, world, outer.Value(), handle);
                if (!found) {
                    return fail(found.Error());
                }

                if (found.Value() == Guid{}) {
                    continue;
                }

                id = found.Value();
                old = PrefabSubobjectNodeGuid(ownerNode.old, id);
            }

            auto made =
                addNode(handle, local != nullptr ? archetype.NodePaths()[*local] : ownerNode.path,
                        old, PrefabSubobjectNodeGuid(ownerNode.fresh, id), true);
            if (!made) {
                return fail(made.Error());
            }

            if (local != nullptr) {
                archetypeFresh[*local] = made.Value();
            }
        }

        // 새 NodeGuid 충돌: 세션 본문 NodeGuid(Actor entityGuid, 대응표 값 — 풀린 노드 자신의 옛
        // 칸 제외, 그 아래 선언 subobject — 소유 노드에서 파생)·이번 새 NodeGuid끼리. 세션은 Actor
        // 목록 변경을 따라가지 않으므로 이미 파괴된 Actor는 건너뛴다(저장되지 않는다).
        HashMap<ObjectHandle, Guid> bodyNodes(allocator);
        Array<ObjectHandle> bodyTree(allocator);
        for (const ObjectHandle actor : session.actors_) {
            auto entity = entityOf(actor);
            if (!entity) {
                if (entity.Error() == ErrorCode::StaleHandle ||
                    entity.Error() == ErrorCode::Destroyed) {
                    continue;
                }

                return fail(entity.Error());
            }

            if (!bodyNodes.Insert(actor, entity.Value())) {
                return fail(ErrorCode::OutOfMemory);
            }

            if (auto walked = world.CollectSubtree(actor, bodyTree); !walked) {
                return fail(walked.Error());
            }
        }

        bool mapFailed = false;
        session.nodes_.ForEach([&](const ObjectHandle& handle, const Guid& value) noexcept {
            if (!byHandle.Contains(handle) && !bodyNodes.Insert(handle, value)) {
                mapFailed = true;
            }
        });
        if (mapFailed) {
            return fail(ErrorCode::OutOfMemory);
        }

        // 본문 선언 subobject(부분 트리는 Outer가 먼저라 소유 NodeGuid를 먼저 안다).
        for (const ObjectHandle handle : bodyTree) {
            if (bodyNodes.Contains(handle)) {
                continue;
            }

            auto origin = objects.GetOrigin(access, handle);
            if (!origin) {
                return fail(origin.Error());
            }

            if (origin.Value() != ObjectOrigin::ClassSubobject) {
                continue;
            }

            auto outer = objects.GetOuter(access, handle);
            if (!outer) {
                return fail(outer.Error());
            }

            const Guid* owner = bodyNodes.Find(outer.Value());
            if (owner == nullptr) {
                continue;
            }

            const Guid ownerNode = *owner;
            auto found = SessionSubobjectId(allocator, world, outer.Value(), handle);
            if (!found) {
                return fail(found.Error());
            }

            if (found.Value() == Guid{}) {
                continue;
            }

            if (!bodyNodes.Insert(handle, PrefabSubobjectNodeGuid(ownerNode, found.Value()))) {
                return fail(ErrorCode::OutOfMemory);
            }
        }

        HashSet<Guid> used(allocator);
        if (!used.Reserve(bodyNodes.Count() + nodes.Size())) {
            return fail(ErrorCode::OutOfMemory);
        }

        bodyNodes.ForEach(
            [&](const ObjectHandle&, const Guid& value) noexcept { (void)used.Add(value); });
        for (const SessionUnpackNode& node : nodes) {
            if (used.Contains(node.fresh)) {
                Log::Error(LogPrefabSessionUnpack,
                           "Prefab {Prefab} session unpack of nested instance {Instance} would "
                           "give a node the NodeGuid {Node} that the prefab body already uses",
                           asset.value, instanceGuid, node.fresh);
                return fail(ErrorCode::InvalidArgument);
            }

            (void)used.Add(node.fresh);
        }

        // 별칭: 풀린 노드마다 (([N] ++ p, X) → 새 NodeGuid), N 원형의 펼친 별칭마다 (([N] ++ from)
        // → 대상의 새 NodeGuid). 경로 한도를 넘는 것은 버린다(풀기 전에 만들 수 없던 주소다).
        Array<PrefabNodeAlias>& sessionAliases = session.aliases_;
        Allocator& aliasAllocator = sessionAliases.GetAllocator();
        Array<PrefabNodeAlias> added(aliasAllocator);
        // 열쇠(from 주소 Entity) → 사슬의 첫 번호, knownNext가 같은 열쇠의 다음 번호다(번호는 세션
        // 별칭 뒤에 이번 별칭 — 합성 주소는 한 열쇠에 같은 대상의 별칭이 여럿이다).
        constexpr uint32 chainEnd = PrefabArchetype::AliasChainEnd;
        const usize capacity = sessionAliases.Size() + nodes.Size() + archetype.Aliases().Size();
        HashMap<Guid, uint32> known(allocator);
        Array<uint32> knownNext(allocator);
        if (!known.Reserve(capacity) || !knownNext.TryReserve(capacity)) {
            return fail(ErrorCode::OutOfMemory);
        }

        auto chain = [&](const Guid& key, uint32 row) noexcept {
            (void)knownNext.TryPushBack(chainEnd);
            auto inserted = known.Insert(key, row);
            if (inserted && inserted.Value() == InsertOutcome::AlreadyPresent) {
                uint32 last = *known.Find(key);
                while (knownNext[last] != chainEnd) {
                    last = knownNext[last];
                }

                knownNext[last] = row;
            }
        };
        for (usize at = 0; at < sessionAliases.Size(); ++at) {
            const PrefabNodeAlias& alias = sessionAliases[at];
            chain(DerivePrefabAddressEntity(alias.from.instancePath.View(), alias.from.node),
                  static_cast<uint32>(at));
        }

        auto addAlias = [&](Span<const Guid> tail, const Guid& from,
                            const Guid& to) noexcept -> Result<void> {
            if (tail.Size() + 1 > MaxPrefabNestingDepth) {
                return Result<void>::Success();
            }

            PrefabNodeAlias alias(aliasAllocator);
            if (!alias.from.instancePath.TryPushBack(instanceGuid) ||
                !alias.from.instancePath.TryAppend(tail)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            alias.from.node = from;
            alias.to = to;
            // 같은 열쇠는 같은 Entity다 — 대상이 다르면 충돌, 같은 from·같은 대상은 이미 있다.
            const Guid key = DerivePrefabAddressEntity(alias.from.instancePath.View(), from);
            const uint32* first = known.Find(key);
            for (uint32 at = first != nullptr ? *first : chainEnd; at != chainEnd;
                 at = knownNext[at]) {
                const PrefabNodeAlias& other = at < sessionAliases.Size()
                                                   ? sessionAliases[at]
                                                   : added[at - sessionAliases.Size()];
                if (!(other.to == to)) {
                    Log::Error(LogPrefabSessionUnpack,
                               "Prefab {Prefab} session unpack of nested instance {Instance} "
                               "makes an alias whose source address already leads to another "
                               "node",
                               asset.value, instanceGuid);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                if (other.from.node == from &&
                    SamePrefabInstancePath(other.from.instancePath.View(),
                                           alias.from.instancePath.View())) {
                    return Result<void>::Success();
                }
            }

            const uint32 row = static_cast<uint32>(sessionAliases.Size() + added.Size());
            if (!added.TryPushBack(Move(alias))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            chain(key, row);
            return Result<void>::Success();
        };
        for (const SessionUnpackNode& node : nodes) {
            if (auto made =
                    addAlias(archetype.Paths()[node.path].path.View(), node.old, node.fresh);
                !made) {
                return fail(made.Error());
            }
        }

        for (const PrefabArchetypeAlias& alias : archetype.Aliases()) {
            const Guid to = archetypeFresh[alias.node];
            if (to == Guid{}) {
                continue;
            }

            if (auto made = addAlias(alias.from.instancePath.View(), alias.from.node, to); !made) {
                return fail(made.Error());
            }
        }

        // 세션 갱신 용량(아래 갱신은 실패하지 않는다).
        usize mapped = 0;
        for (const SessionUnpackNode& node : nodes) {
            mapped += node.mapped ? 1 : 0;
        }

        if (!session.actors_.TryReserve(session.actors_.Size() + live.Size()) ||
            !session.nodes_.Reserve(session.nodes_.Count() + mapped) ||
            !sessionAliases.TryReserve(sessionAliases.Size() + added.Size()) ||
            !state.actors.TryReserve(live.Size()) || !state.nodes.TryReserve(mapped)) {
            return fail(ErrorCode::OutOfMemory);
        }

        // --- 3·4. 떼기와 출처(떼기가 실패하면 그대로다) ---
        if (auto detached =
                prefab_editor_detail::DetachPrefabUnpack(prefabs, nested, state.core, out.objects);
            !detached) {
            return fail(detached.Error());
        }

        record = nullptr;
        // --- 세션 갱신(실패 없는 단계) ---
        state.nestedIndex = static_cast<uint32>(index);
        (void)session.nested_.TryRemoveAt(index);
        for (const ObjectHandle actor : live) {
            (void)session.actors_.TryPushBack(actor);
            (void)state.actors.TryPushBack(actor);
        }

        for (const SessionUnpackNode& node : nodes) {
            if (!node.mapped) {
                continue;
            }

            PrefabSessionUnpackNode entry;
            entry.node = node.handle;
            entry.fresh = node.fresh;
            if (Guid* previous = session.nodes_.Find(node.handle)) {
                entry.previous = *previous;
                entry.hadPrevious = true;
                *previous = node.fresh;
            } else {
                (void)session.nodes_.Insert(node.handle, node.fresh);
            }

            (void)state.nodes.TryPushBack(entry);
        }

        state.aliasesBefore = static_cast<uint32>(sessionAliases.Size());
        for (PrefabNodeAlias& alias : added) {
            (void)sessionAliases.TryPushBack(Move(alias));
        }

        state.aliasesAfter = static_cast<uint32>(sessionAliases.Size());
        out.aliases = state.aliasesAfter - state.aliasesBefore;
        // --- 5. 굽기(마지막 — 변경 통지가 나간다) ---
        const ErrorCode bakeError =
            prefab_editor_detail::BakePrefabUnpack(world, state.core, out.bakedAnchors);
        out.actors = static_cast<uint32>(live.Size());
        out.droppedUnapplied = prefab_editor_detail::ReportPrefabUnpackDropped(state.core);
        if (bakeError != ErrorCode::None) {
            return SessionUnpackFail<void>(failure, bakeError, asset);
        }

        return Result<void>::Success();
    }

    static Result<void> Restore(PrefabLevelPlacements& placements, PrefabEditSession& session,
                                PrefabSessionUnpackState& state,
                                PrefabSessionUnpackRestoreResult& out,
                                AssetDiagnostic* failure) noexcept {
        out.restored = PrefabInstanceId{};
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
        }

        const AssetId asset = session.asset_;
        if (state.core.detached.record.Get() == nullptr) {
            return SessionUnpackFail<void>(failure, ErrorCode::InvalidArgument, asset);
        }

        const Guid instanceGuid = state.core.detached.record->instanceGuid;
        if (auto checked = prefab_editor_detail::CheckPrefabUnpackWorld(placements); !checked) {
            return SessionUnpackFail<void>(failure, checked.Error(), asset);
        }

        // --- 세션 상태 어긋남(바꾸지 않는다) ---
        auto drift = [&](const char* reason) noexcept {
            Log::Error(LogPrefabSessionUnpack,
                       "Prefab {Prefab} session unpack of nested instance {Instance} cannot be "
                       "undone: {Reason}",
                       asset.value, instanceGuid, StringView(reason));
            return SessionUnpackFail<void>(failure, ErrorCode::InvalidArgument, asset);
        };
        if (state.nestedIndex > session.nested_.Size()) {
            return drift("the session has fewer nested instances than when it was unpacked");
        }

        if (session.aliases_.Size() != state.aliasesAfter ||
            state.aliasesBefore > state.aliasesAfter) {
            return drift("the session aliases changed after unpacking");
        }

        const usize actorCount = session.actors_.Size();
        if (actorCount < state.actors.Size()) {
            return drift("the unpacked actors are not the last actors of the session");
        }

        for (usize at = 0; at < state.actors.Size(); ++at) {
            if (session.actors_[actorCount - state.actors.Size() + at] != state.actors[at]) {
                return drift("the unpacked actors are not the last actors of the session");
            }
        }

        for (const PrefabSessionUnpackNode& entry : state.nodes) {
            const Guid* value = session.nodes_.Find(entry.node);
            if (value == nullptr || !(*value == entry.fresh)) {
                return drift("the session node table changed after unpacking");
            }
        }

        PrefabWorld& prefabs = placements.Prefabs();
        if (auto checked =
                prefab_editor_detail::CheckPrefabUnpackRestore(prefabs.GetWorld(), state.core);
            !checked) {
            return SessionUnpackFail<void>(failure, checked.Error(), asset);
        }

        if (!session.nested_.TryReserve(session.nested_.Size() + 1)) {
            return SessionUnpackFail<void>(failure, ErrorCode::OutOfMemory, asset);
        }

        // --- 핵심 되돌리기(AttachInstance → 출처 → 앵커) ---
        auto applied =
            prefab_editor_detail::ApplyPrefabUnpackRestore(prefabs, state.core, out.restored);
        if (!applied && !out.restored.IsValid()) {
            // 붙이지 못했거나 다시 뗐다 — 세션은 그대로다(state는 뗀 항목을 담는다).
            return SessionUnpackFail<void>(failure, applied.Error(), asset);
        }

        // --- 세션을 되돌린다(추적된 인스턴스 — 다시 떼지 못한 실패도 같다) ---
        (void)session.nested_.TryInsert(out.restored, state.nestedIndex);
        for (usize count = 0; count < state.actors.Size(); ++count) {
            (void)session.actors_.TryPopBack();
        }

        for (usize at = state.nodes.Size(); at > 0; --at) {
            const PrefabSessionUnpackNode& entry = state.nodes[at - 1];
            if (!entry.hadPrevious) {
                (void)session.nodes_.Erase(entry.node);
            } else {
                *session.nodes_.Find(entry.node) = entry.previous;
            }
        }

        while (session.aliases_.Size() > state.aliasesBefore) {
            (void)session.aliases_.TryPopBack();
        }

        ClearSessionUnpackState(state);
        if (!applied) {
            return SessionUnpackFail<void>(failure, applied.Error(), asset);
        }

        // --- 풀어 둔 동안 중첩 원형이 저장됐으면 맞춘다(키가 같으면 바꾸지 않는다 — U9) ---
        PrefabPlacementCaptureInput capture;
        capture.guids = session.Guids();
        if (auto rebased = RebasePrefabEditInstance(session, placements, out.restored, capture,
                                                    PrefabRebaseOptions{}, out.rebase);
            !rebased) {
            Log::Warning(LogPrefabSessionUnpack,
                         "Prefab {Prefab} session unpack of nested instance {Instance} was undone "
                         "but rebasing it on the current nested prefab failed: {Error}",
                         asset.value, instanceGuid, rebased.Error());
        }

        return Result<void>::Success();
    }
};

Result<void> UnpackPrefabSessionNested(PrefabLevelPlacements& placements,
                                       PrefabEditSession& session, PrefabInstanceId nested,
                                       PrefabSessionUnpackResult& out,
                                       AssetDiagnostic* failure) noexcept {
    return PrefabSessionUnpackAccess::Unpack(placements, session, nested, out, failure);
}

Result<void> RestorePrefabSessionUnpack(PrefabLevelPlacements& placements,
                                        PrefabEditSession& session, PrefabSessionUnpackState& state,
                                        PrefabSessionUnpackRestoreResult& out,
                                        AssetDiagnostic* failure) noexcept {
    return PrefabSessionUnpackAccess::Restore(placements, session, state, out, failure);
}

} // namespace rocks
