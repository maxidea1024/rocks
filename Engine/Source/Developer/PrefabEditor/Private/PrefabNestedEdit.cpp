#include <Base/Compiler.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabResolve.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>
#include <PrefabEditor/PrefabNestedEdit.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include "PrefabInstanceRespawn.h"

// 편집 세션 인스턴스의 추가 중첩 더하기·빼기다(Docs/Design/Prefab/14-Pf6e3AddedNested.ko.md
// 15.29.18·15.29.20절 PF6e3b). 다시 spawn 몸통은 공용 부품(PrefabInstanceRespawn — Docs/Design/
// Prefab 16.18절)이다.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabNestedEdit{"Prefab"};

// handle과 그 Inner(살아 있으면)를 out 끝에 더한다.
Result<void> AppendWithInners(World& world, ObjectHandle handle,
                              Array<ObjectHandle>& out) noexcept {
    if (handle.IsNull()) {
        return Result<void>::Success();
    }

    if (auto pushed = out.TryPushBack(handle); !pushed) {
        return pushed;
    }

    if (auto collected =
            world.Objects().CollectInners(world.Access(), handle, InnerOrder::DepthFirst, out);
        !collected) {
        if (collected.Error() == ErrorCode::StaleHandle ||
            collected.Error() == ErrorCode::Destroyed) {
            return Result<void>::Success();
        }

        return collected;
    }

    return Result<void>::Success();
}

// Actor의 대표 SceneComponent의 부착 부모다(없거나 읽지 못하면 null).
ObjectHandle AttachParentOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& owner) noexcept { return owner.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return ObjectHandle{};
    }

    auto parent = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& component) noexcept { return component.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

// path가 G 층 경로(머리가 G)인지다.
bool UnderLayer(Span<const Guid> path, const Guid& layer) noexcept {
    return !path.IsEmpty() && path[0] == layer;
}

} // namespace

// 추가 중첩 편집 한 번의 대상이다(세션 인스턴스 또는 레벨 인스턴스 — Docs/Design/Prefab/
// 29-Pf8Cook.ko.md 16.37.3절 B9 1). input은 세션이면 호출자 입력, 레벨이면 sync Capture로 채운
// 사본이다. asset은 로그·진단 주체다(세션 asset 또는 레벨 인스턴스 prefab).
struct PrefabNestedEditTarget {
    // null이면 레벨 인스턴스다(세션 갱신 콜백·순환 검사 없음).
    PrefabEditSession* session = nullptr;
    AssetId asset{};
    const PrefabInstanceEditInput* input = nullptr;
};

// 세션 인스턴스 다시 spawn의 세션 몫이다(15.29.20절 공통 절차 — 몸통은 공용 부품).
struct PrefabNestedEditAccess {
    static bool Contains(const PrefabEditSession& session, PrefabInstanceId id,
                         bool& variant) noexcept {
        if (id.IsValid() && session.variant_ == id) {
            variant = true;
            return true;
        }

        for (const PrefabInstanceId nested : session.nested_) {
            if (id.IsValid() && nested == id) {
                variant = false;
                return true;
            }
        }

        return false;
    }

    // 세션의 old 자리를 next로 바꾼다(next 무효 = 잃음).
    static void Replace(PrefabEditSession& session, PrefabInstanceId old,
                        PrefabInstanceId next) noexcept {
        if (session.variant_ == old) {
            session.variant_ = next;
            return;
        }

        for (PrefabInstanceId& nested : session.nested_) {
            if (nested == old) {
                nested = next;
                return;
            }
        }
    }

    // 공용 부품의 세션 갱신 콜백이다(user = 세션).
    static void OnReplace(PrefabInstanceId old, PrefabInstanceId next, void* user) noexcept {
        Replace(*static_cast<PrefabEditSession*>(user), old, next);
    }

    static void OnForget(ObjectHandle handle, void* user) noexcept {
        static_cast<PrefabEditSession*>(user)->Forget(handle);
    }

    // 1. 입력 검사 → (공용 준비) Settle → 추적 항목 → 지금 상태 Capture(상태 불변). 레벨 대상은
    // 대상 검사를 BeginLevelNestedEdit가 먼저 했다.
    static Result<void> Prepare(const PrefabNestedEditTarget& target, PrefabRespawnPrepared& out,
                                AssetDiagnostic* failure) noexcept {
        const PrefabInstanceEditInput& input = *target.input;
        const AssetId asset = target.asset;
        bool variant = false;
        if (input.placements == nullptr || input.capture.guids.nodeGuid == nullptr ||
            (target.session != nullptr && !Contains(*target.session, input.instance, variant))) {
            Log::Error(LogPrefabNestedEdit,
                       "Prefab {Prefab} nested edit needs placements, a target instance and the "
                       "capture node guids",
                       asset.value);
            (void)PrefabEditFail(failure, ErrorCode::InvalidArgument, asset);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return PreparePrefabRespawn(*input.placements, input.instance, input.capture, variant,
                                    asset, out, failure);
    }

    // 2–8. 행 훑기 → (공용 다시 spawn) before → 파괴·Settle → spawn(실패면 되돌림) → 행 다시 잇기 →
    // 세션 갱신(레벨 대상은 없음). nextIssues는 다음 원형 spawn이 성공했을 때만 붙인다(더하기
    // Capture 진단, 빼기 수집·S1 진단). 되돌리면 S Capture 진단을 붙인다(15.29.22절 R1).
    static Result<PrefabInstanceId>
    Respawn(const PrefabNestedEditTarget& target, PrefabRespawnPrepared& prepared,
            const SharedPtr<const PrefabArchetype>& next, const PrefabPlacement& placement,
            Span<const PrefabOverrideIssue> nextIssues, AssetDiagnostic* failure) noexcept {
        const PrefabInstanceEditInput& input = *target.input;
        const AssetId asset = target.asset;
        PrefabRespawnRows rows(prepared.prefabs->GetAllocator());
        PrefabRespawnPrepared* const instances[] = {&prepared};
        if (auto walked =
                WalkPrefabRespawnRows(*prepared.world, *prepared.prefabs, prepared.record->level,
                                      instances, input.capture.addedRoots, asset, rows, failure);
            !walked) {
            return Result<PrefabInstanceId>::Failure(walked.Error());
        }

        PrefabRespawnInput respawn;
        respawn.asset = asset;
        respawn.addedRoots = input.capture.addedRoots;
        respawn.guids = input.capture.guids;
        respawn.issues = input.issues;
        respawn.before = input.before;
        respawn.current = input.current;
        if (target.session != nullptr) {
            Hooks(*target.session, respawn);
        }

        return RespawnPrefabInstance(prepared, rows, 0, respawn, next, placement, nextIssues,
                                     failure);
    }

    static void Hooks(PrefabEditSession& session, PrefabRespawnInput& input) noexcept {
        input.replace = &OnReplace;
        input.forget = &OnForget;
        input.user = &session;
    }
};

bool PrefabSessionContains(const PrefabEditSession& session, PrefabInstanceId id,
                           bool& variant) noexcept {
    return PrefabNestedEditAccess::Contains(session, id, variant);
}

void PrefabSessionRespawnHooks(PrefabEditSession& session, PrefabRespawnInput& input) noexcept {
    PrefabNestedEditAccess::Hooks(session, input);
}

namespace {

// 공개 함수 첫머리: failure를 비우고 current에 지금 id를 둔다(상태 불변 실패면 그대로 남는다).
void Start(const PrefabInstanceEditInput& input, AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    if (input.current != nullptr) {
        *input.current = input.instance;
    }
}

// 지금 원형의 층 재료다(기준 원형과 층마다 원형 — 평범한 원형이면 그 원형과 빈 목록).
const SharedPtr<const PrefabArchetype>& LayerBase(const PrefabRespawnPrepared& prepared) noexcept {
    const SharedPtr<const PrefabArchetype>& archetype = prepared.current.archetype;
    return archetype->LayeredBase().Get() != nullptr ? archetype->LayeredBase() : archetype;
}

// 층 원형을 만든다(names는 World Registry pool — 편집기 공급과 같다).
Result<SharedPtr<const PrefabArchetype>>
MakeLayered(PrefabRespawnPrepared& prepared, const SharedPtr<const PrefabArchetype>& base,
            const PrefabOverrideSet& set, Span<const SharedPtr<const PrefabArchetype>> layers,
            AssetDiagnostic* failure) noexcept {
    ObjectRegistry& registry = prepared.world->Objects();
    return MakePrefabLayeredArchetype(prepared.prefabs->GetAllocator(), registry.Types(),
                                      registry.Names(), base, set, layers, nullptr, failure);
}

// G가 지금 인스턴스 안의 NodeGuid·경로 머리·추가 노드와 겹치는지다.
bool OverlapsInstance(const PrefabRespawnPrepared& prepared, const Guid& node) noexcept {
    const PrefabArchetype& archetype = *prepared.current.archetype;
    for (const PrefabNodeInfo& info : archetype.NodeInfo()) {
        if (info.node == node) {
            return true;
        }
    }

    for (const PrefabArchetypePath& path : archetype.Paths()) {
        if (UnderLayer(path.path.View(), node)) {
            return true;
        }
    }

    const PrefabOverrideSet& set = prepared.current.placement.overrides;
    for (const PrefabNodeAddress& address : set.addresses) {
        if (address.node == node || UnderLayer(address.instancePath.View(), node)) {
            return true;
        }
    }

    return false;
}

// G 순환 판정(15.29.20절 S2 — 머리 걷기, 뿌리 = 세션 asset에 중첩 배치 G 하나).
Result<void> CheckCycle(const PrefabInstanceEditInput& input, PrefabRespawnPrepared& prepared,
                        AssetId session, const Guid& node, AssetId prefab,
                        const Transform& transform, AssetDiagnostic* failure) noexcept {
    Allocator& allocator = prepared.prefabs->GetAllocator();
    TypeRegistry& types = prepared.world->Objects().Types();
    Array<PrefabPlacement> nested(allocator);
    PrefabPlacement placement(allocator);
    placement.instanceGuid = node;
    placement.transform = transform;
    if (auto assigned = placement.prefab.TryAssign(prefab, StringView()); !assigned) {
        return assigned;
    }

    if (auto pushed = nested.TryPushBack(Move(placement)); !pushed) {
        return pushed;
    }

    PrefabArchetypeCache scratch(allocator);
    PrefabEditorArchetypes source{input.set, &scratch, &types, &allocator};
    PrefabChainRoot root;
    root.asset = session;
    root.nested = nested.View();
    auto walked = CheckPrefabResolveChain(MakeEditorPrefabResolveSources(source), allocator, types,
                                          ClassDefaultsConfiguration::Editor, root, failure);
    if (!walked) {
        // 뿌리를 지나는 순환은 호출자 입력 오류다(저장과 같은 판정 — 15.29.3절 7).
        if (walked.Error() == ErrorCode::CorruptData && failure != nullptr &&
            failure->code == AssetDiagnosticCode::PrefabCycle && failure->related == session) {
            failure->error = ErrorCode::InvalidArgument;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return walked;
    }

    return Result<void>::Success();
}

} // namespace

Result<PrefabInstanceId> RespawnPrefabEditInstance(PrefabEditSession& session,
                                                   const PrefabInstanceEditInput& input,
                                                   const PrefabInstanceEditState& state,
                                                   AssetDiagnostic* failure) noexcept {
    const AssetId asset = session.Asset();
    Start(input, failure);
    Allocator& allocator = input.placements != nullptr
                               ? input.placements->Prefabs().GetAllocator()
                               : state.placement.overrides.addresses.GetAllocator();
    PrefabRespawnPrepared prepared(allocator);
    const PrefabNestedEditTarget target{&session, asset, &input};
    if (auto begun = PrefabNestedEditAccess::Prepare(target, prepared, failure); !begun) {
        return Result<PrefabInstanceId>::Failure(begun.Error());
    }

    // state는 이 인스턴스의 기록이어야 한다(같은 열쇠, state 원형과 기록이 같은 prefab).
    const PrefabInstanceRecord& record = *prepared.record;
    if (state.archetype.Get() == nullptr ||
        state.archetype->Asset() != state.placement.prefab.asset ||
        state.placement.instanceGuid != record.instanceGuid) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} respawn state does not belong to instance {Instance}",
                   asset.value, record.instanceGuid);
        return PrefabEditFail(failure, ErrorCode::InvalidArgument, asset);
    }

    // 다른 prefab의 state(Make variant 되돌리기 — Docs/Design/Prefab/21-Pf7dMakeVariant.ko.md
    // 16.30.1절 D9)는 중첩 원소만 받고, 세션 prefab과 순환하지 않아야 한다.
    const AssetId stateAsset = state.archetype->Asset();
    if (stateAsset != record.asset) {
        bool variant = false;
        if (!PrefabSessionContains(session, input.instance, variant) || variant ||
            input.set == nullptr) {
            Log::Error(LogPrefabNestedEdit,
                       "Prefab {Prefab} respawn state of instance {Instance} uses another prefab "
                       "{State}; only a nested instance of the session may change its prefab, "
                       "and the package set is needed to check for cycles",
                       asset.value, record.instanceGuid, stateAsset.value);
            return PrefabEditFail(failure, ErrorCode::InvalidArgument, asset);
        }

        if (auto acyclic = CheckCycle(input, prepared, asset, record.instanceGuid, stateAsset,
                                      state.placement.transform, failure);
            !acyclic) {
            return Result<PrefabInstanceId>::Failure(acyclic.Error());
        }
    }

    // spawn의 계약(Editor 구성, 층 목록과 집합 NestedInstance 일치)을 파괴 전에 본다(15.29.22절
    // R3).
    StringView reason;
    if (state.archetype->Configuration() != ClassDefaultsConfiguration::Editor ||
        !MatchPrefabLayeredNested(state.archetype->LayeredNested(), state.placement.overrides,
                                  &reason)) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} respawn state for instance {Instance} does not match its "
                   "archetype: {Reason}",
                   asset.value, record.instanceGuid,
                   reason.IsEmpty() ? StringView("not an editor archetype") : reason);
        return PrefabEditFail(failure, ErrorCode::InvalidArgument, asset);
    }

    return PrefabNestedEditAccess::Respawn(target, prepared, state.archetype, state.placement, {},
                                           failure);
}

namespace {

// 추가 중첩 더하기 몸통이다(세션·레벨 공용 — 대상 꼴 검사와 Start는 부르는 쪽 몫). 세션 대상만
// 순환 검사를 한다(16.37.3절 B9 1).
Result<PrefabInstanceId> AddNestedLayer(const PrefabNestedEditTarget& target, Guid node,
                                        AssetId prefab, const Transform& transform,
                                        AssetDiagnostic* failure) noexcept {
    using Out = Result<PrefabInstanceId>;
    const PrefabInstanceEditInput& input = *target.input;
    const AssetId asset = target.asset;
    if (input.placements == nullptr) {
        return PrefabEditFail(failure, ErrorCode::InvalidArgument, asset);
    }

    Allocator& allocator = input.placements->Prefabs().GetAllocator();
    PrefabRespawnPrepared prepared(allocator);
    if (auto begun = PrefabNestedEditAccess::Prepare(target, prepared, failure); !begun) {
        return Out::Failure(begun.Error());
    }

    // G: 0이면 발급, 아니면 인스턴스 안에서 겹치지 않아야 한다.
    if (node == Guid{}) {
        auto issued = TryNewGuid();
        if (!issued) {
            return PrefabEditFail(failure, issued.Error(), asset);
        }

        node = issued.Value();
    } else if (OverlapsInstance(prepared, node)) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} added nested instance {Node} overlaps a node or nested "
                   "instance of the edited instance",
                   asset.value, node);
        return PrefabEditFail(failure, ErrorCode::AlreadyExists, asset,
                              AssetDiagnosticCode::PrefabDuplicateNodeGuid);
    }

    if (target.session != nullptr) {
        if (auto checked = CheckCycle(input, prepared, asset, node, prefab, transform, failure);
            !checked) {
            Log::Error(LogPrefabNestedEdit,
                       "Prefab {Prefab} cannot add nested prefab {Nested}: {Error}", asset.value,
                       prefab.value, ErrorCodeName(checked.Error()));
            return PrefabEditFail(failure, checked.Error(), asset);
        }
    }

    // 새 G 원형 공급(MakePlacementLayeredArchetype와 같은 계약).
    const PrefabPlacementArchetypes& archetypes = input.placements->Archetypes();
    auto source = archetypes.resolve(prefab, failure, archetypes.user);
    if (!source) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} could not get the archetype of added nested prefab "
                   "{Nested}: {Error}",
                   asset.value, prefab.value, ErrorCodeName(source.Error()));
        return PrefabEditFail(failure, source.Error(), prefab);
    }

    if (source.Value().archetype.Get() == nullptr || source.Value().archetype->Asset() != prefab) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} was supplied no archetype or another asset's archetype for "
                   "added nested prefab {Nested}",
                   asset.value, prefab.value);
        return PrefabEditFail(failure, ErrorCode::InvalidArgument, prefab);
    }

    if (source.Value().lease.IsValid()) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} added nested prefab {Nested} comes from a resident (leased) "
                   "archetype supply, which a layered archetype cannot hold",
                   asset.value, prefab.value);
        return PrefabEditFail(failure, ErrorCode::Unsupported, prefab);
    }

    // P' = S + 끝에 NestedInstance(G).
    PrefabPlacement next(allocator);
    if (auto copied = CopyPrefabEditPlacement(prepared.current.placement, next); !copied) {
        return PrefabEditFail(failure, copied.Error(), asset);
    }

    PrefabNodeAddress address(allocator);
    address.node = node;
    PrefabAddedNode added(allocator);
    added.kind = PrefabAddedNodeKind::NestedInstance;
    added.transform = transform;
    if (auto assigned = added.prefab.TryAssign(prefab, StringView()); !assigned) {
        return PrefabEditFail(failure, assigned.Error(), asset);
    }

    if (!next.overrides.addresses.TryPushBack(Move(address)) ||
        !next.overrides.added.TryPushBack(Move(added))) {
        return PrefabEditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    // A' = 지금 층 재료 + 새 G 원형.
    Array<SharedPtr<const PrefabArchetype>> layers(allocator);
    for (const PrefabLayeredNested& layer : prepared.current.archetype->LayeredNested()) {
        if (!layers.TryPushBack(layer.archetype)) {
            return PrefabEditFail(failure, ErrorCode::OutOfMemory, asset);
        }
    }

    if (!layers.TryPushBack(source.Value().archetype)) {
        return PrefabEditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    auto made = MakeLayered(prepared, LayerBase(prepared), next.overrides, layers.View(), failure);
    if (!made) {
        return PrefabEditFail(failure, made.Error(), asset);
    }

    // P' = S + G라 S Capture 진단이 새 상태의 진단이다.
    return PrefabNestedEditAccess::Respawn(target, prepared, made.Value(), next,
                                           prepared.captureIssues.View(), failure);
}

// 추가 중첩 빼기 몸통이다(세션·레벨 공용 — 대상 꼴 검사와 Start는 부르는 쪽 몫).
Result<PrefabInstanceId> RemoveNestedLayer(const PrefabNestedEditTarget& target, Guid node,
                                           AssetDiagnostic* failure) noexcept {
    using Out = Result<PrefabInstanceId>;
    const PrefabInstanceEditInput& input = *target.input;
    const AssetId asset = target.asset;
    if (input.placements == nullptr) {
        return PrefabEditFail(failure, ErrorCode::InvalidArgument, asset);
    }

    Allocator& allocator = input.placements->Prefabs().GetAllocator();
    PrefabRespawnPrepared prepared(allocator);
    if (auto begun = PrefabNestedEditAccess::Prepare(target, prepared, failure); !begun) {
        return Out::Failure(begun.Error());
    }

    World& world = *prepared.world;
    const PrefabInstanceRecord& record = *prepared.record;
    const PrefabArchetype& archetype = *prepared.current.archetype;
    const Span<const PrefabLayeredNested> layered = archetype.LayeredNested();
    usize removedLayer = layered.Size();
    for (usize index = 0; index < layered.Size(); ++index) {
        if (layered[index].node == node) {
            removedLayer = index;
        }
    }

    if (removedLayer == layered.Size()) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} edited instance has no added nested instance {Node}",
                   asset.value, node);
        return PrefabEditFail(failure, ErrorCode::NotFound, asset);
    }

    // 남은 층의 최소 집합 R(NestedInstance만 — 층 원형 뼈대와 수집 spawned)과 층 재료.
    PrefabOverrideSet remaining(allocator);
    Array<SharedPtr<const PrefabArchetype>> layers(allocator);
    for (usize index = 0; index < layered.Size(); ++index) {
        if (index == removedLayer) {
            continue;
        }

        const PrefabLayeredNested& layer = layered[index];
        PrefabNodeAddress address(allocator);
        address.node = layer.node;
        PrefabAddedNode added(allocator);
        added.kind = PrefabAddedNodeKind::NestedInstance;
        added.transform = layer.transform;
        if (auto assigned = added.prefab.TryAssign(layer.prefab, StringView()); !assigned) {
            return PrefabEditFail(failure, assigned.Error(), asset);
        }

        if (!remaining.addresses.TryPushBack(Move(address)) ||
            !remaining.added.TryPushBack(Move(added)) || !layers.TryPushBack(layer.archetype)) {
            return PrefabEditFail(failure, ErrorCode::OutOfMemory, asset);
        }
    }

    SharedPtr<const PrefabArchetype> next = archetype.LayeredBase();
    if (!layers.IsEmpty()) {
        auto made =
            MakeLayered(prepared, archetype.LayeredBase(), remaining, layers.View(), failure);
        if (!made) {
            return PrefabEditFail(failure, made.Error(), asset);
        }

        next = Move(made.Value());
    }

    // 노드 대응: A' 노드 k마다 지금 원형의 같은 주소 노드 handle. 스크립트 재생성이 잃은 노드
    // (record.lostNodes — 지금 원형 번호)는 A' 번호로 옮긴다(Docs/Design/ScriptRuntime/
    // 28-EI6-Plan.ko.md 32.80절 c6c-D5 — 수집 입력은 A' 번호다, 오름차순).
    Array<ObjectHandle> nodes(allocator);
    Array<uint32> lostNodes(allocator);
    if (!nodes.TryResize(next->NodeCount()) || !lostNodes.TryReserve(record.lostNodes.Size())) {
        return PrefabEditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    const auto wasLost = [&record](uint32 node) noexcept {
        usize low = 0;
        usize high = record.lostNodes.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (record.lostNodes[middle] < node) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        return low < record.lostNodes.Size() && record.lostNodes[low] == node;
    };

    const Span<const PrefabNodeInfo> nextInfo = next->NodeInfo();
    for (uint32 index = 0; index < next->NodeCount(); ++index) {
        const Span<const Guid> path = next->Paths()[next->NodePaths()[index]].path.View();
        auto found = archetype.FindNode(path, nextInfo[index].node);
        if (!found || found.Value() >= record.nodes.Size()) {
            Log::Error(LogPrefabNestedEdit,
                       "Prefab {Prefab} remove nested {Layer}: node {Node} of the next archetype "
                       "is missing from the current archetype",
                       asset.value, node, nextInfo[index].node);
            return PrefabEditFail(failure, ErrorCode::InvalidArgument, asset);
        }

        nodes[index] = record.nodes[found.Value()];
        if (wasLost(found.Value()) && !lostNodes.TryPushBack(index)) {
            return PrefabEditFail(failure, ErrorCode::OutOfMemory, asset);
        }
    }

    // 추적 항목의 추가 노드 대응은 spawn 집합의 added와 평행하다(계약 — 다르면 파괴 전 거부).
    const PrefabOverrideSet& spawnedSet = record.overrides;
    if (record.added.Size() != spawnedSet.added.Size()) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} edited instance has {Count} added node handles for {Entries} "
                   "added entries",
                   asset.value, record.added.Size(), spawnedSet.added.Size());
        return PrefabEditFail(failure, ErrorCode::InvalidArgument, asset);
    }

    // G 층 노드와 그 아래 객체는 수집에서 뺀다(파괴하지 않는다 — removed).
    Array<ObjectHandle> removed(allocator);
    HashSet<ObjectHandle> layerHandles(allocator);
    for (uint32 index = 0; index < archetype.NodeCount(); ++index) {
        const Span<const Guid> path = archetype.Paths()[archetype.NodePaths()[index]].path.View();
        if (!UnderLayer(path, node) || index >= record.nodes.Size() ||
            record.nodes[index].IsNull()) {
            continue;
        }

        if (auto marked = layerHandles.Add(record.nodes[index]); !marked) {
            return PrefabEditFail(failure, marked.Error(), asset);
        }

        if (auto appended = AppendWithInners(world, record.nodes[index], removed); !appended) {
            return PrefabEditFail(failure, appended.Error(), asset);
        }
    }

    // S1 — 세션이 G 층 원형 노드에 바로 더한 객체(원형 노드도 추적 추가 노드도 아닌 Inner)도 함께
    // 빠진다(뺀 하위 나무의 뿌리마다 진단 — 15.29.22절 R2).
    Array<PrefabOverrideIssue> dropIssues(allocator);
    HashSet<ObjectHandle> known(allocator);
    for (const ObjectHandle handle : record.nodes) {
        if (auto marked = known.Add(handle); !marked) {
            return PrefabEditFail(failure, marked.Error(), asset);
        }
    }

    for (const PrefabSpawnedNode& spawnedNode : record.added) {
        if (auto marked = known.Add(spawnedNode.handle); !marked) {
            return PrefabEditFail(failure, marked.Error(), asset);
        }
    }

    for (const ObjectHandle handle : removed) {
        if (known.Contains(handle)) {
            continue;
        }

        auto outer = world.Objects().GetOuter(world.Access(), handle);
        if (!outer || !layerHandles.Contains(outer.Value())) {
            continue;
        }

        auto guid = input.capture.guids.nodeGuid(handle, input.capture.guids.user);
        PushPrefabEditIssue(dropIssues, AssetDiagnosticCode::PrefabAddedNodeParentMissing,
                            PrefabOverrideEntryKind::Added, PrefabOverrideBodyEntry,
                            guid ? guid.Value() : Guid{}, PrefabIssueNoPath);
    }

    // S1 — G 층 노드를 부모 사슬에 둔 추가 노드는 함께 빠진다(진단).
    const uint32 archetypeNodes = spawnedSet.archetypeNodes;
    Array<uint8> dropped(allocator);
    Array<PrefabSpawnedNode> added(allocator);
    if (!dropped.TryResize(record.added.Size()) || !added.TryReserve(record.added.Size())) {
        return PrefabEditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    for (usize index = 0; index < record.added.Size(); ++index) {
        const PrefabAddedNode& entry = spawnedSet.added[index];
        if (entry.kind == PrefabAddedNodeKind::NestedInstance) {
            // 뺄 G 자리만 버린다(남은 층은 spawned R이 낸다 — 자리는 null handle).
            if (record.added[index].node == node) {
                dropped[index] = 1;
                continue;
            }

            (void)added.TryPushBack(record.added[index]);
            continue;
        }

        bool drop = false;
        const uint32 parent = entry.parent;
        if (parent != 0 && parent <= archetypeNodes && parent <= spawnedSet.addresses.Size()) {
            drop = UnderLayer(spawnedSet.addresses[parent - 1].instancePath.View(), node);
        } else if (parent > archetypeNodes && parent - archetypeNodes - 1 < index) {
            drop = dropped[parent - archetypeNodes - 1] != 0;
        }

        if (!drop) {
            (void)added.TryPushBack(record.added[index]);
            continue;
        }

        dropped[index] = 1;
        // 만들어지지 않은 노드(옮긴 항목 — null handle)는 수집 옮기기가 버리며 Warning을 낸다.
        if (record.added[index].handle.IsNull()) {
            continue;
        }

        PushPrefabEditIssue(dropIssues, AssetDiagnosticCode::PrefabAddedNodeParentMissing,
                            PrefabOverrideEntryKind::Added, PrefabOverrideBodyEntry,
                            record.added[index].node, PrefabIssueNoPath);
        if (auto appended = AppendWithInners(world, record.added[index].handle, removed);
            !appended) {
            return PrefabEditFail(failure, appended.Error(), asset);
        }
    }

    // S1 — G 층 노드(또는 빠지는 세션 Actor)에 부착한 세션 Actor도 빠진다(5에서 파괴된다).
    const Span<const ObjectHandle> roots = input.capture.addedRoots;
    Array<uint8> rootDropped(allocator);
    Array<ObjectHandle> keptRoots(allocator);
    HashSet<ObjectHandle> removedSet(allocator);
    if (!rootDropped.TryResize(roots.Size()) || !keptRoots.TryReserve(roots.Size())) {
        return PrefabEditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    for (const ObjectHandle handle : removed) {
        if (auto marked = removedSet.Add(handle); !marked) {
            return PrefabEditFail(failure, marked.Error(), asset);
        }
    }

    for (bool changed = true; changed;) {
        changed = false;
        for (usize index = 0; index < roots.Size(); ++index) {
            if (rootDropped[index] != 0 || roots[index].IsNull()) {
                continue;
            }

            const ObjectHandle parent = AttachParentOf(world, roots[index]);
            if (parent.IsNull() || !removedSet.Contains(parent)) {
                continue;
            }

            rootDropped[index] = 1;
            changed = true;
            const usize before = removed.Size();
            if (auto appended = AppendWithInners(world, roots[index], removed); !appended) {
                return PrefabEditFail(failure, appended.Error(), asset);
            }

            for (usize at = before; at < removed.Size(); ++at) {
                if (auto marked = removedSet.Add(removed[at]); !marked) {
                    return PrefabEditFail(failure, marked.Error(), asset);
                }
            }

            auto guid = input.capture.guids.nodeGuid(roots[index], input.capture.guids.user);
            PushPrefabEditIssue(dropIssues, AssetDiagnosticCode::PrefabAddedNodeParentMissing,
                                PrefabOverrideEntryKind::Added, PrefabOverrideBodyEntry,
                                guid ? guid.Value() : Guid{}, PrefabIssueNoPath);
        }
    }

    for (usize index = 0; index < roots.Size(); ++index) {
        if (rootDropped[index] == 0) {
            (void)keptRoots.TryPushBack(roots[index]);
        }
    }

    // 수집 → P'(항목 값 그대로의 instanceGuid·prefab·baseRevision). transform은 S Capture의 레벨
    // 좌표다 — 추적 항목은 World 좌표라 옮긴 Level에서 다르다(Docs/Design/Prefab 16.45.13절).
    PrefabPlacement placement(allocator);
    placement.instanceGuid = record.instanceGuid;
    placement.baseRevision = record.resolvedRevision;
    placement.transform = prepared.current.placement.transform;
#if ROCKS_WITH_EDITOR_DATA
    placement.folderId = record.folderId;
    if (auto named = placement.label.TryAssign(record.label.View()); !named) {
        return PrefabEditFail(failure, named.Error(), asset);
    }
#endif

    if (!placement.entityFrame.TryAppend(record.entityFrame.View())) {
        return PrefabEditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    if (auto assigned = placement.prefab.TryAssign(record.asset, StringView()); !assigned) {
        return PrefabEditFail(failure, assigned.Error(), asset);
    }

    PrefabCollectInput collect;
    collect.instanceGuid = record.instanceGuid;
    collect.entityFrame = record.entityFrame.View();
    collect.nodes = nodes.View();
    collect.added = added.View();
    collect.addedRoots = keptRoots.View();
    collect.guids = input.capture.guids;
    collect.explicitOverrides = input.capture.explicitOverrides;
    collect.spawned = layers.IsEmpty() ? nullptr : &remaining;
    collect.removed = removed.View();
    // 고아·검토 항목을 옮긴다 — 뺀 G 층 안 주소의 항목은 사용자가 지운 대상처럼 버린다
    // (Docs/Design/Prefab 16.18절).
    const Guid removedLayers[] = {node};
    collect.carried.set = &record.overrides;
    collect.carried.entries = record.unapplied.View();
    collect.carried.incomplete = record.unappliedIncomplete;
    collect.lostNodes = lostNodes.View();
    collect.carried.removedLayers = removedLayers;

    Array<PrefabOverrideIssue> nextIssues(allocator);
    if (auto collected = CollectPrefabOverrides(*prepared.prefabs, *next, collect,
                                                placement.overrides, &nextIssues, failure);
        !collected) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} could not record the instance without nested instance "
                   "{Layer}: {Error}",
                   asset.value, node, ErrorCodeName(collected.Error()));
        return PrefabEditFail(failure, collected.Error(), asset);
    }

    // 새 상태의 진단은 P' 수집 진단과 S1 진단이다(S Capture 진단은 되돌릴 때만).
    if (!nextIssues.TryAppend(dropIssues.View())) {
        return PrefabEditFail(failure, ErrorCode::OutOfMemory, asset);
    }

    return PrefabNestedEditAccess::Respawn(target, prepared, next, placement, nextIssues.View(),
                                           failure);
}

// 레벨 대상 편집 입력의 사본이다(sync Capture로 채운 세션 꼴 입력과 addedRoots 사본).
struct LevelNestedEdit {
    explicit LevelNestedEdit(Allocator& allocator) noexcept : roots(allocator) {
    }

    PrefabInstanceEditInput edit;
    Array<ObjectHandle> roots;
    PrefabNestedEditTarget target;
};

// 레벨 대상 공개 함수 첫머리다: failure를 비우고 current에 지금 id를 둔다.
void StartLevel(const PrefabLevelInstanceEditInput& input, AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    if (input.current != nullptr) {
        *input.current = input.instance;
    }
}

// sync 없는 레벨 대상 입력이다(InvalidArgument와 Error 로그).
Result<PrefabInstanceId> LevelSyncMissing(const PrefabLevelInstanceEditInput& input,
                                          AssetDiagnostic* failure) noexcept {
    StartLevel(input, failure);
    Log::Error(LogPrefabNestedEdit, "Prefab level instance nested edit needs the placement sync");
    return PrefabEditFail(failure, ErrorCode::InvalidArgument, AssetId{});
}

// 레벨 대상 앞부분이다(16.37.3절 B9 1): failure 비우기·current → 세션 null 검사 → 편집
// World 검사·Settle → 추적 항목 → 세션 원소 아님 → sync fill로 Capture 입력. 전파의
// FindLevelTarget·RespawnPrefabPlacementInstance와 같은 판정이다.
Result<void> BeginLevelNestedEdit(const PrefabLevelInstanceEditInput& input, LevelNestedEdit& out,
                                  AssetDiagnostic* failure) noexcept {
    StartLevel(input, failure);
    auto fail = [&](ErrorCode error, AssetId asset) noexcept {
        (void)PrefabEditFail(failure, error, asset);
        return Result<void>::Failure(error);
    };

    bool nullSession = false;
    for (const PrefabEditSession* session : input.sessions) {
        nullSession = nullSession || session == nullptr;
    }

    if (nullSession) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab level instance nested edit got a null editing session");
        return fail(ErrorCode::InvalidArgument, AssetId{});
    }

    PrefabLevelPlacements& placements = input.sync->Placements();
    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
    if (world.Kind() != WorldKind::Editor ||
        prefabs.Configuration() != ClassDefaultsConfiguration::Editor) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab level instance nested edit runs only in an editor world with the "
                   "editor configuration");
        return fail(ErrorCode::Unsupported, AssetId{});
    }

    if (auto settled = world.Settle(); !settled) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab level instance nested edit could not settle the editor world: {Error}",
                   ErrorCodeName(settled.Error()));
        return fail(settled.Error(), AssetId{});
    }

    const PrefabInstanceRecord* record = prefabs.FindInstance(input.instance);
    if (record == nullptr || record->archetype.Get() == nullptr) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab level instance nested edit target is not a tracked prefab instance");
        return fail(ErrorCode::StaleHandle, AssetId{});
    }

    for (const PrefabEditSession* session : input.sessions) {
        bool variant = false;
        if (PrefabNestedEditAccess::Contains(*session, input.instance, variant)) {
            Log::Error(LogPrefabNestedEdit,
                       "Prefab {Prefab} instance {Instance} belongs to an editing session; add or "
                       "remove its nested instances through the session",
                       record->asset.value, record->instanceGuid);
            return fail(ErrorCode::InvalidArgument, record->asset);
        }
    }

    PrefabInstanceEditInput& edit = out.edit;
    if (auto filled = input.sync->FillCaptureInput(input.instance, *record, edit.capture);
        !filled) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} instance {Instance} could not fill its capture input: {Error}",
                   record->asset.value, record->instanceGuid, ErrorCodeName(filled.Error()));
        return fail(filled.Error(), record->asset);
    }

    // fill이 준 addedRoots는 fill 쪽 임시 칸일 수 있어 사본을 쓴다(전파 OwnRoots와 같다).
    if (auto copied = out.roots.TryAppend(edit.capture.addedRoots); !copied) {
        return fail(copied.Error(), record->asset);
    }

    edit.capture.addedRoots = out.roots.View();
    edit.placements = &placements;
    edit.instance = input.instance;
    edit.issues = input.issues;
    edit.before = input.before;
    edit.current = input.current;
    out.target.session = nullptr;
    out.target.asset = record->asset;
    out.target.input = &edit;
    return Result<void>::Success();
}

} // namespace

Result<PrefabInstanceId> AddPrefabAddedNested(PrefabEditSession& session,
                                              const PrefabInstanceEditInput& input, Guid node,
                                              AssetId prefab, const Transform& transform,
                                              AssetDiagnostic* failure) noexcept {
    const AssetId asset = session.Asset();
    Start(input, failure);
    if (prefab.IsNull() || input.set == nullptr) {
        Log::Error(LogPrefabNestedEdit,
                   "Prefab {Prefab} add nested instance needs a prefab and a package set",
                   asset.value);
        return PrefabEditFail(failure, ErrorCode::InvalidArgument, asset);
    }

    if (prefab == asset) {
        Log::Error(LogPrefabNestedEdit, "Prefab {Prefab} cannot add an instance of itself",
                   asset.value);
        return PrefabEditFail(failure, ErrorCode::InvalidArgument, asset,
                              AssetDiagnosticCode::PrefabCycle);
    }

    const PrefabNestedEditTarget target{&session, asset, &input};
    return AddNestedLayer(target, node, prefab, transform, failure);
}

Result<PrefabInstanceId> RemovePrefabAddedNested(PrefabEditSession& session,
                                                 const PrefabInstanceEditInput& input, Guid node,
                                                 AssetDiagnostic* failure) noexcept {
    Start(input, failure);
    const PrefabNestedEditTarget target{&session, session.Asset(), &input};
    return RemoveNestedLayer(target, node, failure);
}

Result<PrefabInstanceId> AddLevelInstanceAddedNested(const PrefabLevelInstanceEditInput& input,
                                                     Guid node, AssetId prefab,
                                                     const Transform& transform,
                                                     AssetDiagnostic* failure) noexcept {
    if (input.sync == nullptr) {
        return LevelSyncMissing(input, failure);
    }

    // 인자 검사는 Settle·fill 전이다(어기면 상태 불변 — 세션 판과 같은 순서).
    if (prefab.IsNull()) {
        StartLevel(input, failure);
        Log::Error(LogPrefabNestedEdit, "Prefab level instance add nested instance needs a prefab");
        return PrefabEditFail(failure, ErrorCode::InvalidArgument, AssetId{});
    }

    LevelNestedEdit level(input.sync->Placements().Prefabs().GetAllocator());
    if (auto begun = BeginLevelNestedEdit(input, level, failure); !begun) {
        return Result<PrefabInstanceId>::Failure(begun.Error());
    }

    return AddNestedLayer(level.target, node, prefab, transform, failure);
}

Result<PrefabInstanceId> RemoveLevelInstanceAddedNested(const PrefabLevelInstanceEditInput& input,
                                                        Guid node,
                                                        AssetDiagnostic* failure) noexcept {
    if (input.sync == nullptr) {
        return LevelSyncMissing(input, failure);
    }

    LevelNestedEdit level(input.sync->Placements().Prefabs().GetAllocator());
    if (auto begun = BeginLevelNestedEdit(input, level, failure); !begun) {
        return Result<PrefabInstanceId>::Failure(begun.Error());
    }

    return RemoveNestedLayer(level.target, node, failure);
}

} // namespace rocks
