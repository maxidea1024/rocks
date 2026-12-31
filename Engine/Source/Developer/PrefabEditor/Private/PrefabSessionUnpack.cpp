#include <AssetRuntime/AssetDiagnosticCode.h>
#include <PrefabEditor/PrefabUnpack.h>

#include "PrefabApplyPlanInternal.h"
#include "PrefabUnpackCore.h"
#include "PrefabUnpackLayers.h"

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
// 16.32.6절 U13·U15, 25-Pf7e3c2Session.ko.md 16.33.14절). 레벨 풀기와 같은 핵심(모으기 → 떼기 →
// 출처 → 굽기 — 한 층 풀기면 모으기 → 나누기 → 출처 → J 앵커 → 굽기)에 풀린 노드의 새 본문
// NodeGuid, 세션 자리·Actor·대응표 갱신과 주소 별칭·접두 별칭을 더한다.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabSessionUnpack{"Prefab.Unpack"};

// 풀린 노드가 원형 노드가 아님을 뜻하는 원형 노드 번호다(추가 노드·원형 밖 선언 subobject).
constexpr uint32 SessionNoArchetypeNode = NumericLimits<uint32>::Max();
// 객체가 어느 J에도 속하지 않음을 뜻하는 J 번호다.
constexpr uint32 SessionNoPart = NumericLimits<uint32>::Max();
// 기존 별칭이 대상을 바꾸지 않음을 뜻하는 다시 걸기 번호다.
constexpr uint32 SessionNoRetarget = NumericLimits<uint32>::Max();
// J 소유 Actor를 찾는 Outer 사슬 걷기 상한이다(Actor 아래 Component·선언 subobject 깊이보다 넉넉
// 하다 — 고리 같은 계약 위반에서 멈춘다).
constexpr uint32 SessionOuterWalkLimit = 256;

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
    // 원형 노드 번호다(원형 노드가 아니면 SessionNoArchetypeNode — 넓힌 옛 경로 확인이 쓴다).
    uint32 archetypeNode = SessionNoArchetypeNode;
    Guid old;
    Guid fresh;
    // 대응표에 넣는 노드다(Actor는 entityGuid, 선언 subobject는 소유 노드에서 파생 — 넣지 않는다).
    bool mapped = false;
};

// J로 가는 빈 경로 노드 하나다(16.33.16절 S13): NodeGuid G와 J 번호(층 순서).
struct SessionUnpackLeft {
    Guid node;
    uint32 part = 0;
};

void ClearSessionUnpackState(PrefabSessionUnpackState& state) noexcept {
    state.core.detached = PrefabDetachedInstance{};
    state.core.split.original = PrefabDetachedInstance{};
    state.core.split.bodyActors.Clear();
    state.core.split.parts.Clear();
    state.core.origins.Clear();
    state.core.anchors.Clear();
    state.core.subtree.Clear();
    state.core.reanchored.Clear();
    state.core.remainingChecks.Clear();
    state.nestedIndex = 0;
    state.actors.Clear();
    state.nodes.Clear();
    state.aliasesBefore = 0;
    state.aliasesAfter = 0;
    state.pathAliasesBefore = 0;
    state.pathAliasesAfter = 0;
    state.retargeted.Clear();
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

// VisitPrefabAliasSources에 람다를 넘기는 다리다(user가 그 람다를 가리킨다).
template <class F>
Result<void> SessionUnpackVisitSource(Span<const Guid> oldPath, void* user) noexcept {
    return (*static_cast<F*>(user))(oldPath);
}

// path가 archetype 경로 행인지다.
bool SessionUnpackIsPathRow(const PrefabArchetype& archetype, Span<const Guid> path) noexcept {
    for (const PrefabArchetypePath& row : archetype.Paths()) {
        if (SamePrefabInstancePath(row.path.View(), path)) {
            return true;
        }
    }

    return false;
}

// 옛 경로 path가 archetype 안 정방향 해석(경로 행이 아니면 가장 긴 접두 별칭 from을 그 to로
// 바꾸기를 되풀이 — PrefabArchetype::FindNode의 경로 바꾸기)으로 target이 되는지다(16.33.14절 S5
// 가림 확인). 바꿀 때마다 경로가 줄어 끝난다.
bool SessionUnpackPathLeadsTo(const PrefabArchetype& archetype, Span<const Guid> path,
                              Span<const Guid> target) noexcept {
    if (path.Size() > MaxPrefabNestingDepth) {
        return false;
    }

    Guid current[MaxPrefabNestingDepth];
    Guid next[MaxPrefabNestingDepth];
    usize size = path.Size();
    for (usize at = 0; at < size; ++at) {
        current[at] = path[at];
    }

    for (uint32 step = 0; step <= MaxPrefabNestingDepth; ++step) {
        const Span<const Guid> view(current, size);
        if (SamePrefabInstancePath(view, target)) {
            return true;
        }

        if (SessionUnpackIsPathRow(archetype, view)) {
            return false;
        }

        const PrefabArchetypePathAlias* alias = archetype.FindPathAlias(view);
        if (alias == nullptr || alias->from.Size() > size) {
            return false;
        }

        const usize rest = size - alias->from.Size();
        const usize length = alias->to.Size() + rest;
        if (length > MaxPrefabNestingDepth || length >= size) {
            return false;
        }

        for (usize at = 0; at < alias->to.Size(); ++at) {
            next[at] = alias->to[at];
        }

        for (usize at = 0; at < rest; ++at) {
            next[alias->to.Size() + at] = current[alias->from.Size() + at];
        }

        for (usize at = 0; at < length; ++at) {
            current[at] = next[at];
        }

        size = length;
    }

    return false;
}

} // namespace

struct PrefabSessionUnpackAccess {
    static Result<void> Unpack(PrefabLevelPlacements& placements, PrefabEditSession& session,
                               PrefabInstanceId nested, PrefabSessionUnpackResult& out,
                               AssetDiagnostic* failure,
                               const PrefabUnpackOptions& options) noexcept {
        PrefabSessionUnpackState& state = out.before;
        ClearSessionUnpackState(state);
        out.actors = 0;
        out.objects = 0;
        out.bakedAnchors = 0;
        out.droppedUnapplied = 0;
        out.aliases = 0;
        out.pathAliases = 0;
        out.remaining.Clear();
        out.droppedLayers = 0;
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
        if (record->archetype.Get() == nullptr) {
            Log::Error(LogPrefabSessionUnpack,
                       "Prefab {Prefab} session unpack of nested instance {Instance} found no "
                       "archetype on the tracked instance",
                       asset.value, instanceGuid);
            return SessionUnpackFail<void>(failure, ErrorCode::InvalidArgument, asset);
        }

        // 나누기 뒤에도 원형을 쥔다(뗀 항목도 쥐지만 이 함수 안 수명을 분명히 한다).
        const SharedPtr<const PrefabArchetype> held = record->archetype;
        const PrefabArchetype& archetype = *held;
        auto fail = [&](ErrorCode error,
                        AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
            ClearSessionUnpackState(state);
            return SessionUnpackFail<void>(failure, error, asset, code);
        };
        // --- 1b. 한 층 풀기: 낡은 원형 거부와 남는 인스턴스 J 만들기(바꾸지 않는다 — S2) ---
        prefab_editor_detail::PrefabUnpackLayers layers(allocator);
        const bool outermost = options.mode == PrefabUnpackMode::Outermost &&
                               prefab_editor_detail::HasPrefabDirectLayers(archetype);
        if (outermost) {
            if (options.set == nullptr) {
                Log::Error(LogPrefabSessionUnpack,
                           "Prefab {Prefab} session unpack of nested instance {Instance} keeps "
                           "its nested instances and needs the editor package set to read their "
                           "overrides",
                           asset.value, instanceGuid);
                return SessionUnpackFail<void>(failure, ErrorCode::InvalidArgument, asset);
            }

            auto changed = prefab_editor_detail::PrefabInstanceArchetypeChanged(
                placements.Archetypes(), *record, failure);
            if (!changed) {
                return SessionUnpackFail<void>(failure, changed.Error(), asset);
            }

            if (changed.Value()) {
                Log::Error(LogPrefabSessionUnpack,
                           "Prefab {Prefab} session nested instance {Instance} was spawned from an "
                           "older archetype; rebase first before unpacking it one level",
                           asset.value, instanceGuid);
                return SessionUnpackFail<void>(failure, ErrorCode::InvalidArgument, asset);
            }

            Array<ObjectHandle> alive(allocator);
            if (!alive.TryReserve(record->actors.Size())) {
                return SessionUnpackFail<void>(failure, ErrorCode::OutOfMemory, asset);
            }

            for (const ObjectHandle actor : record->actors) {
                if (world.GetActorLedgerInstance(actor) == nested.slot) {
                    (void)alive.TryPushBack(actor);
                }
            }

            if (auto built = prefab_editor_detail::BuildPrefabUnpackLayers(
                    placements, *options.set, nested, *record, alive.View(), layers, failure);
                !built) {
                return SessionUnpackFail<void>(failure, built.Error(), asset);
            }
        }

        const bool split = !layers.parts.IsEmpty();
        // --- 2. 모은다(바꾸지 않는다 — 한 층 풀기면 본문 Actor만) ---
        Array<ObjectHandle> live(allocator);
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        if (auto collected = prefab_editor_detail::CollectPrefabUnpack(
                world, *record, nested, live, state.core, code, layers.remaining.View());
            !collected) {
            return fail(collected.Error(), code);
        }

        // 세션 Actors()에 붙일 본문 Actor다(나누면 어느 J에도 없는 Actor — live 순).
        const Span<const ObjectHandle> bodyActors = split ? layers.body.View() : live.View();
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
        auto addNode = [&](ObjectHandle handle, uint32 path, uint32 archetypeNode, const Guid& old,
                           const Guid& derived, bool subobject) noexcept -> Result<Guid> {
            SessionUnpackNode node;
            node.handle = handle;
            node.path = path;
            node.archetypeNode = archetypeNode;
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
        // 원형 노드(선언 subobject는 소유 노드를 안 뒤에 — 아래). J로 가는 노드는 본문 부분 트리에
        // 없어 빠진다(S3).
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

            auto added = addNode(handle, archetype.NodePaths()[node], node, info[node].node,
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
                    handle, 0, SessionNoArchetypeNode, node,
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
                        local != nullptr ? *local : SessionNoArchetypeNode, old,
                        PrefabSubobjectNodeGuid(ownerNode.fresh, id), true);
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

        // J로 가는 빈 경로 노드(16.33.16절 S13): N 원형 경로가 []인데 J Actor 부분 트리에 있는 원형
        // 노드·N 집합 추가 Object 노드·그 선언 subobject다. 옛 주소 ([N], G)를 ([J], G)로 잇는다(J
        // 집합에서 같은 NodeGuid G다).
        HashMap<ObjectHandle, uint32> actorPart(allocator);
        HashMap<ObjectHandle, SessionUnpackLeft> leftOwners(allocator);
        HashMap<Guid, uint32> leftPart(allocator);
        HashMap<Guid, uint32> layerPart(allocator);
        Array<SessionUnpackLeft> leftNodes(allocator);
        // 원형 노드 번호 → J 번호 + 1(0이면 J로 가지 않는다)이다.
        Array<uint32> archetypeLeft(allocator);
        if (!archetypeLeft.TryResize(split ? archetype.NodeCount() : 0) ||
            !layerPart.Reserve(layers.layers.Size())) {
            return fail(ErrorCode::OutOfMemory);
        }

        for (usize part = 0; part < layers.layers.Size(); ++part) {
            if (!layerPart.Insert(layers.layers[part], static_cast<uint32>(part))) {
                return fail(ErrorCode::OutOfMemory);
            }

            for (const ObjectHandle actor : layers.parts[part].record->actors) {
                if (!actorPart.Insert(actor, static_cast<uint32>(part))) {
                    return fail(ErrorCode::OutOfMemory);
                }
            }
        }

        // handle을 소유한 J 번호다(Outer 사슬을 Actor까지 걷는다 — 없으면 SessionNoPart).
        auto partOf = [&](ObjectHandle handle) noexcept -> Result<uint32> {
            ObjectHandle at = handle;
            for (uint32 step = 0; step < SessionOuterWalkLimit && !at.IsNull(); ++step) {
                if (const uint32* found = actorPart.Find(at)) {
                    return Result<uint32>::Success(*found);
                }

                if (world.With<Actor>(at, [](Actor&) noexcept {})) {
                    break;
                }

                auto outer = objects.GetOuter(access, at);
                if (!outer) {
                    return Result<uint32>::Failure(outer.Error());
                }

                at = outer.Value();
            }

            return Result<uint32>::Success(SessionNoPart);
        };
        auto addLeft = [&](ObjectHandle handle, const Guid& node, uint32 part,
                           bool owner) noexcept -> bool {
            const SessionUnpackLeft left{node, part};
            return leftNodes.TryPushBack(left) && leftPart.Insert(node, part) &&
                   (!owner || leftOwners.Insert(handle, left));
        };
        if (split) {
            for (uint32 node = 0; node < archetype.NodeCount() && node < record->nodes.Size();
                 ++node) {
                const ObjectHandle handle = record->nodes[node];
                if (archetype.NodePaths()[node] != 0 || handle.IsNull() || tree.Contains(handle)) {
                    continue;
                }

                auto part = partOf(handle);
                if (!part) {
                    return fail(part.Error());
                }

                if (part.Value() == SessionNoPart) {
                    continue;
                }

                archetypeLeft[node] = part.Value() + 1;
                if (!addLeft(handle, info[node].node, part.Value(), false)) {
                    return fail(ErrorCode::OutOfMemory);
                }
            }

            for (usize index = 0; index < record->added.Size() && index < set.added.Size();
                 ++index) {
                const ObjectHandle handle = record->added[index].handle;
                if (set.added[index].kind != PrefabAddedNodeKind::Object || handle.IsNull() ||
                    tree.Contains(handle)) {
                    continue;
                }

                auto part = partOf(handle);
                if (!part) {
                    return fail(part.Error());
                }

                if (part.Value() != SessionNoPart &&
                    !addLeft(handle, record->added[index].node, part.Value(), true)) {
                    return fail(ErrorCode::OutOfMemory);
                }
            }

            // 추가 노드의 선언 subobject(부분 트리는 Outer가 먼저라 소유 노드를 먼저 안다).
            Array<ObjectHandle> leftTree(allocator);
            for (usize part = 0; part < layers.parts.Size(); ++part) {
                for (const ObjectHandle actor : layers.parts[part].record->actors) {
                    if (auto walked = world.CollectSubtree(actor, leftTree); !walked) {
                        return fail(walked.Error());
                    }
                }
            }

            for (const ObjectHandle handle : leftTree) {
                if (leftOwners.Contains(handle)) {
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

                const SessionUnpackLeft* owner = leftOwners.Find(outer.Value());
                if (owner == nullptr) {
                    continue;
                }

                const SessionUnpackLeft ownerLeft = *owner;
                auto found = SessionSubobjectId(allocator, world, outer.Value(), handle);
                if (!found) {
                    return fail(found.Error());
                }

                if (found.Value() == Guid{}) {
                    continue;
                }

                if (!addLeft(handle, PrefabSubobjectNodeGuid(ownerLeft.node, found.Value()),
                             ownerLeft.part, true)) {
                    return fail(ErrorCode::OutOfMemory);
                }
            }
        }

        // J 번호 part의 instanceGuid다(나누기 전에 읽는다 — SplitInstance가 J 항목을 옮긴다).
        auto partGuid = [&](uint32 part) noexcept {
            return layers.parts[part].record->instanceGuid;
        };
        // 기존 별칭 대상 다시 걸기(16.33.16절 S14): 대상 경로 머리가 N인 세션 별칭의 대상 (N, rest,
        // X)를 본문 새 NodeGuid·([J] ++ rest[1..], X)·([J], X)로 바꾼다. 어느 것도 아니면(파괴된
        // 노드) 그대로 둔다 — 저장이 머리가 중첩 배치가 아니므로 버린다.
        Array<PrefabNodeAlias>& sessionAliases = session.aliases_;
        HashMap<Guid, Guid> bodyByAddress(allocator);
        Array<uint32> retargetOf(allocator);
        if (!bodyByAddress.Reserve(nodes.Size()) || !retargetOf.TryResize(sessionAliases.Size())) {
            return fail(ErrorCode::OutOfMemory);
        }

        for (const SessionUnpackNode& node : nodes) {
            (void)bodyByAddress.Insert(
                DerivePrefabAddressEntity(archetype.Paths()[node.path].path.View(), node.old),
                node.fresh);
        }

        Allocator& retargetAllocator = state.retargeted.GetAllocator();
        for (usize at = 0; at < sessionAliases.Size(); ++at) {
            retargetOf[at] = SessionNoRetarget;
            PrefabNodeAlias& alias = sessionAliases[at];
            if (alias.toPath.IsEmpty() || !(alias.toPath[0] == instanceGuid)) {
                continue;
            }

            const Span<const Guid> rest = alias.toPath.View().Slice(1, alias.toPath.Size() - 1);
            PrefabSessionUnpackRetarget entry(retargetAllocator);
            entry.alias = static_cast<uint32>(at);
            entry.previous = alias.to;
            entry.to = alias.to;
            bool moved = false;
            bool copied = entry.previousPath.TryAppend(alias.toPath.View()).IsOk();
            if (const Guid* fresh = bodyByAddress.Find(DerivePrefabAddressEntity(rest, alias.to))) {
                entry.to = *fresh;
                moved = true;
            } else if (rest.IsEmpty()) {
                if (const uint32* part = leftPart.Find(alias.to)) {
                    copied = copied && entry.toPath.TryPushBack(partGuid(*part));
                    moved = true;
                }
            } else if (const uint32* part = layerPart.Find(rest[0])) {
                copied = copied && entry.toPath.TryPushBack(partGuid(*part)) &&
                         entry.toPath.TryAppend(rest.Slice(1, rest.Size() - 1));
                moved = true;
            }

            if (!copied || !alias.toPath.TryReserve(entry.toPath.Size())) {
                return fail(ErrorCode::OutOfMemory);
            }

            if (!moved) {
                continue;
            }

            retargetOf[at] = static_cast<uint32>(state.retargeted.Size());
            if (!state.retargeted.TryPushBack(Move(entry))) {
                return fail(ErrorCode::OutOfMemory);
            }
        }

        // 별칭(S4): 풀린 노드마다 (([N] ++ p, X) → 새 NodeGuid), N 원형의 펼친 별칭 가운데 대상이
        // 본문으로 풀린 것마다 (([N] ++ from) → 대상의 새 NodeGuid). 두 옛 경로 모두 N 원형의 접두
        // 별칭으로 넓힌 옛 경로까지 더한다(정방향 FindNode가 같은 노드로 풀 때만). 경로 한도를 넘는
        // 것은 버린다(풀기 전에 만들 수 없던 주소다). J로 가는 빈 경로 노드와 그 노드를 대상으로
        // 하는 N 원형 별칭은 대상 경로 [J]로 둔다(S13).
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

        auto chain = [&](const Guid& key, uint32 row) noexcept -> bool {
            if (!knownNext.TryPushBack(chainEnd)) {
                return false;
            }

            auto inserted = known.Insert(key, row);
            if (!inserted) {
                return false;
            }

            if (inserted.Value() == InsertOutcome::AlreadyPresent) {
                uint32 last = *known.Find(key);
                while (knownNext[last] != chainEnd) {
                    last = knownNext[last];
                }

                knownNext[last] = row;
            }

            return true;
        };
        for (usize at = 0; at < sessionAliases.Size(); ++at) {
            const PrefabNodeAlias& alias = sessionAliases[at];
            if (!chain(DerivePrefabAddressEntity(alias.from.instancePath.View(), alias.from.node),
                       static_cast<uint32>(at))) {
                return fail(ErrorCode::OutOfMemory);
            }
        }

        // 기존 별칭 번호 at의 대상이다(다시 걸 별칭은 바꾼 값).
        auto sameTarget = [&](uint32 at, const Guid& to, Span<const Guid> toPath) noexcept {
            if (at < sessionAliases.Size() && retargetOf[at] != SessionNoRetarget) {
                const PrefabSessionUnpackRetarget& entry = state.retargeted[retargetOf[at]];
                return entry.to == to && SamePrefabInstancePath(entry.toPath.View(), toPath);
            }

            const PrefabNodeAlias& other =
                at < sessionAliases.Size() ? sessionAliases[at] : added[at - sessionAliases.Size()];
            return other.to == to && SamePrefabInstancePath(other.toPath.View(), toPath);
        };
        auto addAlias = [&](Span<const Guid> tail, const Guid& from, const Guid& to,
                            Span<const Guid> toPath = {}) noexcept -> Result<void> {
            if (tail.Size() + 1 > MaxPrefabNestingDepth) {
                return Result<void>::Success();
            }

            PrefabNodeAlias alias(aliasAllocator);
            if (!alias.from.instancePath.TryPushBack(instanceGuid) ||
                !alias.from.instancePath.TryAppend(tail) || !alias.toPath.TryAppend(toPath)) {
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
                if (!sameTarget(at, to, toPath)) {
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
            if (!added.TryPushBack(Move(alias)) || !chain(key, row)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<void>::Success();
        };
        for (const SessionUnpackNode& node : nodes) {
            const Span<const Guid> path = archetype.Paths()[node.path].path.View();
            if (auto made = addAlias(path, node.old, node.fresh); !made) {
                return fail(made.Error());
            }

            // 넓힌 옛 경로: 원형 노드는 FindNode가 같은 노드로 풀 때, 원형 밖 선언 subobject는
            // 경로가 정방향으로 p가 되고 그 주소에 다른 원형 노드가 없을 때만 더한다.
            auto widen = [&](Span<const Guid> oldPath) noexcept -> Result<void> {
                bool same = false;
                if (node.archetypeNode != SessionNoArchetypeNode) {
                    auto found = archetype.FindNode(oldPath, node.old);
                    same = found && found.Value() == node.archetypeNode;
                } else {
                    same = SessionUnpackPathLeadsTo(archetype, oldPath, path) &&
                           !archetype.FindNode(oldPath, node.old);
                }

                return same ? addAlias(oldPath, node.old, node.fresh) : Result<void>::Success();
            };
            if (auto visited = VisitPrefabAliasSources(
                    archetype, path, &SessionUnpackVisitSource<decltype(widen)>, &widen);
                !visited) {
                return fail(visited.Error());
            }
        }

        // J로 가는 빈 경로 노드: ([N], G) → ([J], G)(S13 — 빈 경로라 넓힐 옛 경로가 없다).
        for (const SessionUnpackLeft& left : leftNodes) {
            const Guid toPath[] = {partGuid(left.part)};
            if (auto made = addAlias({}, left.node, left.node, Span<const Guid>(toPath, 1));
                !made) {
                return fail(made.Error());
            }
        }

        for (const PrefabArchetypeAlias& alias : archetype.Aliases()) {
            // 대상: 본문으로 풀린 노드면 새 NodeGuid, J로 가는 빈 경로 노드면 ([J], G)(S13)다.
            // 둘 다 아니면 J 경로 행 아래 노드([N, L] → J 뒤 J 원형의 별칭이 잇는다)이거나 죽은
            // 노드다.
            Guid to = archetypeFresh[alias.node];
            Guid toPath[1] = {};
            usize toLength = 0;
            if (to == Guid{} && split && archetypeLeft[alias.node] != 0) {
                to = info[alias.node].node;
                toPath[0] = partGuid(archetypeLeft[alias.node] - 1);
                toLength = 1;
            }

            if (to == Guid{}) {
                continue;
            }

            const Span<const Guid> target(toPath, toLength);
            const Span<const Guid> path = alias.from.instancePath.View();
            if (auto made = addAlias(path, alias.from.node, to, target); !made) {
                return fail(made.Error());
            }

            auto widen = [&](Span<const Guid> oldPath) noexcept -> Result<void> {
                auto found = archetype.FindNode(oldPath, alias.from.node);
                return found && found.Value() == alias.node
                           ? addAlias(oldPath, alias.from.node, to, target)
                           : Result<void>::Success();
            };
            if (auto visited = VisitPrefabAliasSources(
                    archetype, path, &SessionUnpackVisitSource<decltype(widen)>, &widen);
                !visited) {
                return fail(visited.Error());
            }
        }

        // 접두 별칭(S5 — J마다): [N, L] → J, N 원형에서 정방향으로 [L]이 되는 옛 경로 s마다
        // [N] ++ s → J. 세션에 같은 from이 같은 to로 있으면 더하지 않고 다른 to면 거부한다.
        Array<PrefabPathAlias>& sessionPaths = session.pathAliases_;
        Allocator& pathAllocator = sessionPaths.GetAllocator();
        Array<PrefabPathAlias> addedPaths(pathAllocator);
        auto addPathAlias = [&](Span<const Guid> tail, const Guid& to) noexcept -> Result<void> {
            if (tail.Size() + 1 > MaxPrefabNestingDepth) {
                return Result<void>::Success();
            }

            PrefabPathAlias alias(pathAllocator);
            if (!alias.from.TryPushBack(instanceGuid) || !alias.from.TryAppend(tail)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            alias.to = to;
            const usize total = sessionPaths.Size() + addedPaths.Size();
            for (usize at = 0; at < total; ++at) {
                const PrefabPathAlias& other = at < sessionPaths.Size()
                                                   ? sessionPaths[at]
                                                   : addedPaths[at - sessionPaths.Size()];
                if (!SamePrefabInstancePath(other.from.View(), alias.from.View())) {
                    continue;
                }

                if (other.to == to) {
                    return Result<void>::Success();
                }

                Log::Error(LogPrefabSessionUnpack,
                           "Prefab {Prefab} session unpack of nested instance {Instance} makes a "
                           "path alias whose source path already leads to another nested "
                           "instance",
                           asset.value, instanceGuid);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (!addedPaths.TryPushBack(Move(alias))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<void>::Success();
        };
        for (usize part = 0; part < layers.parts.Size(); ++part) {
            const Guid layerPath[1] = {layers.layers[part]};
            const Span<const Guid> layer(layerPath, 1);
            const Guid to = layers.parts[part].record->instanceGuid;
            if (auto made = addPathAlias(layer, to); !made) {
                return fail(made.Error());
            }

            auto compose = [&](Span<const Guid> oldPath) noexcept -> Result<void> {
                return SessionUnpackPathLeadsTo(archetype, oldPath, layer)
                           ? addPathAlias(oldPath, to)
                           : Result<void>::Success();
            };
            if (auto visited = VisitPrefabAliasSources(
                    archetype, layer, &SessionUnpackVisitSource<decltype(compose)>, &compose);
                !visited) {
                return fail(visited.Error());
            }
        }

        // 세션 갱신 용량(아래 갱신은 실패하지 않는다).
        usize mapped = 0;
        for (const SessionUnpackNode& node : nodes) {
            mapped += node.mapped ? 1 : 0;
        }

        const usize parts = layers.parts.Size();
        if (!session.actors_.TryReserve(session.actors_.Size() + bodyActors.Size()) ||
            !session.nodes_.Reserve(session.nodes_.Count() + mapped) ||
            !sessionAliases.TryReserve(sessionAliases.Size() + added.Size()) ||
            !sessionPaths.TryReserve(sessionPaths.Size() + addedPaths.Size()) ||
            !session.nested_.TryReserve(session.nested_.Size() + parts) ||
            !state.actors.TryReserve(bodyActors.Size()) || !state.nodes.TryReserve(mapped) ||
            !out.remaining.TryReserve(parts)) {
            return fail(ErrorCode::OutOfMemory);
        }

        // --- 3·4. 나누기(출처·J 앵커는 뒤에) 또는 떼기와 출처(실패하면 그대로다) ---
        if (split) {
            if (auto divided =
                    prefab_editor_detail::SplitPrefabUnpack(prefabs, nested, layers, state.core);
                !divided) {
                return fail(divided.Error());
            }
        } else if (auto detached = prefab_editor_detail::DetachPrefabUnpack(
                       prefabs, nested, state.core, out.objects);
                   !detached) {
            return fail(detached.Error());
        }

        record = nullptr;
        // --- 세션 갱신(실패 없는 단계 — S6) ---
        state.nestedIndex = static_cast<uint32>(index);
        (void)session.nested_.TryRemoveAt(index);
        for (usize part = 0; part < state.core.split.parts.Size(); ++part) {
            (void)session.nested_.TryInsert(state.core.split.parts[part], index + part);
            (void)out.remaining.TryPushBack(state.core.split.parts[part]);
        }

        for (const ObjectHandle actor : bodyActors) {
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

        // 기존 별칭 대상 바꾸기(S14 — 용량은 앞에서 잡았다).
        for (const PrefabSessionUnpackRetarget& entry : state.retargeted) {
            PrefabNodeAlias& alias = sessionAliases[entry.alias];
            alias.to = entry.to;
            alias.toPath.Clear();
            (void)alias.toPath.TryAppend(entry.toPath.View());
        }

        state.aliasesBefore = static_cast<uint32>(sessionAliases.Size());
        for (PrefabNodeAlias& alias : added) {
            (void)sessionAliases.TryPushBack(Move(alias));
        }

        state.aliasesAfter = static_cast<uint32>(sessionAliases.Size());
        out.aliases = state.aliasesAfter - state.aliasesBefore;
        state.pathAliasesBefore = static_cast<uint32>(sessionPaths.Size());
        for (PrefabPathAlias& alias : addedPaths) {
            (void)sessionPaths.TryPushBack(Move(alias));
        }

        state.pathAliasesAfter = static_cast<uint32>(sessionPaths.Size());
        out.pathAliases = state.pathAliasesAfter - state.pathAliasesBefore;
        out.droppedLayers = layers.droppedLayers;
        // --- 5. 출처·J 루트 앵커(나눴으면)와 굽기(마지막 — 변경 통지가 나간다) ---
        const ErrorCode bakeError =
            split ? prefab_editor_detail::FinishPrefabUnpackSplit(world, layers, state.core,
                                                                  out.objects, out.bakedAnchors)
                  : prefab_editor_detail::BakePrefabUnpack(world, state.core, out.bakedAnchors);
        out.actors = static_cast<uint32>(bodyActors.Size());
        out.droppedUnapplied =
            prefab_editor_detail::ReportPrefabUnpackDropped(state.core) + layers.droppedEntries;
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
        const bool split = state.core.detached.record.Get() == nullptr;
        const PrefabInstanceRecord* unpacked =
            split ? state.core.split.original.record.Get() : state.core.detached.record.Get();
        if (unpacked == nullptr) {
            return SessionUnpackFail<void>(failure, ErrorCode::InvalidArgument, asset);
        }

        const Guid instanceGuid = unpacked->instanceGuid;
        // 세션 Nested()에 J가 들어간 칸 수다(되돌리기 적용이 split.parts를 비우므로 먼저 센다).
        const usize parts = split ? state.core.split.parts.Size() : 0;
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
        if (state.nestedIndex + parts > session.nested_.Size()) {
            return drift("the session has fewer nested instances than when it was unpacked");
        }

        if (session.aliases_.Size() != state.aliasesAfter ||
            state.aliasesBefore > state.aliasesAfter) {
            return drift("the session aliases changed after unpacking");
        }

        if (session.pathAliases_.Size() != state.pathAliasesAfter ||
            state.pathAliasesBefore > state.pathAliasesAfter) {
            return drift("the session path aliases changed after unpacking");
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

        for (const PrefabSessionUnpackRetarget& entry : state.retargeted) {
            if (entry.alias >= state.aliasesBefore) {
                return drift("a retargeted alias is not an earlier alias");
            }

            PrefabNodeAlias& alias = session.aliases_[entry.alias];
            if (!(alias.to == entry.to) ||
                !SamePrefabInstancePath(alias.toPath.View(), entry.toPath.View())) {
                return drift("a retargeted alias changed after unpacking");
            }

            // 옛 대상 경로 자리(되쓰기는 실패하지 않는다).
            if (!alias.toPath.TryReserve(entry.previousPath.Size())) {
                return SessionUnpackFail<void>(failure, ErrorCode::OutOfMemory, asset);
            }
        }

        PrefabWorld& prefabs = placements.Prefabs();
        // J 확인을 본문 확인보다 먼저 한다(레벨 되돌리기와 같다). J를 세션 안에서 다시 spawn하면
        // 세션 원소도 새 id로 바뀌므로 열쇠로 찾은 지금 id와 세션 자리가 같아야 한다.
        Array<PrefabInstanceId> found(prefabs.GetAllocator());
        if (split) {
            if (auto checked =
                    prefab_editor_detail::CheckPrefabUnpackSplitRestore(prefabs, state.core, found);
                !checked) {
                return SessionUnpackFail<void>(failure, checked.Error(), asset);
            }

            for (usize part = 0; part < parts; ++part) {
                if (session.nested_[state.nestedIndex + part] != found[part]) {
                    return drift("the remaining nested instances moved in the session");
                }
            }
        }

        if (auto checked =
                prefab_editor_detail::CheckPrefabUnpackRestore(prefabs.GetWorld(), state.core);
            !checked) {
            return SessionUnpackFail<void>(failure, checked.Error(), asset);
        }

        if (!session.nested_.TryReserve(session.nested_.Size() + 1)) {
            return SessionUnpackFail<void>(failure, ErrorCode::OutOfMemory, asset);
        }

        if (split) {
            if (auto committed =
                    prefab_editor_detail::CommitPrefabUnpackSplitParts(prefabs, state.core, found);
                !committed) {
                return SessionUnpackFail<void>(failure, committed.Error(), asset);
            }
        }

        // --- 핵심 되돌리기(떼기: AttachInstance → 출처 → 앵커, 나누기: J 앵커 → UnsplitInstance
        // → 출처 → 본문 앵커) ---
        auto applied =
            split
                ? prefab_editor_detail::ApplyPrefabUnpackSplitRestore(prefabs, state.core,
                                                                      out.restored)
                : prefab_editor_detail::ApplyPrefabUnpackRestore(prefabs, state.core, out.restored);
        if (!applied && !out.restored.IsValid()) {
            // 붙이지 못했거나 다시 뗐다 — 세션은 그대로다(state는 뗀·나눈 상태를 담는다).
            return SessionUnpackFail<void>(failure, applied.Error(), asset);
        }

        // --- 세션을 되돌린다(추적된 인스턴스 — 본문 앵커 실패도 같다) ---
        for (usize part = 0; part < parts; ++part) {
            (void)session.nested_.TryRemoveAt(state.nestedIndex);
        }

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

        for (const PrefabSessionUnpackRetarget& entry : state.retargeted) {
            PrefabNodeAlias& alias = session.aliases_[entry.alias];
            alias.to = entry.previous;
            alias.toPath.Clear();
            (void)alias.toPath.TryAppend(entry.previousPath.View());
        }

        while (session.pathAliases_.Size() > state.pathAliasesBefore) {
            (void)session.pathAliases_.TryPopBack();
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
                                       PrefabSessionUnpackResult& out, AssetDiagnostic* failure,
                                       const PrefabUnpackOptions& options) noexcept {
    return PrefabSessionUnpackAccess::Unpack(placements, session, nested, out, failure, options);
}

Result<void> RestorePrefabSessionUnpack(PrefabLevelPlacements& placements,
                                        PrefabEditSession& session, PrefabSessionUnpackState& state,
                                        PrefabSessionUnpackRestoreResult& out,
                                        AssetDiagnostic* failure) noexcept {
    return PrefabSessionUnpackAccess::Restore(placements, session, state, out, failure);
}

} // namespace rocks
