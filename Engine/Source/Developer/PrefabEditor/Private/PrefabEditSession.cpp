#include <AssetRuntime/Package.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabRevision.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <World/World.h>

// 프리팹 편집 열기·NodeGuid 세션이다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.7절 PF3d,
// 13-Pf6eEditor.ko.md 15.29.10절 PF6e2).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabEditSession{"Prefab"};

Result<void> OpenFail(AssetDiagnostic* failure, ErrorCode error, AssetId asset,
                      AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
    }

    return Result<void>::Failure(error);
}

// 아래 단계가 채운 진단을 넘긴다(error·asset이 비었으면 채운다).
Result<void> OpenForward(AssetDiagnostic* failure, ErrorCode error, AssetId asset) noexcept {
    if (failure != nullptr) {
        if (failure->error == ErrorCode::None) {
            failure->error = error;
        }

        if (failure->asset.IsNull()) {
            failure->asset = asset;
        }
    }

    return Result<void>::Failure(error);
}

bool HasNestedInstance(const PrefabOverrideSet& set) noexcept {
    for (const PrefabAddedNode& node : set.added) {
        if (node.kind == PrefabAddedNodeKind::NestedInstance) {
            return true;
        }
    }

    return false;
}

// 행 대상 찾기 문맥이다(대상 주소 머리 = 연 중첩 NodeGuid — 15.29.10절 5).
struct RowTargets {
    PrefabWorld* prefabs = nullptr;
    // 연 Level의 레벨 인스턴스 Guid다(아니면 0 — PrefabInstanceKey가 instanceGuid 그대로).
    Guid levelInstance;
    AssetId asset{};
};

Result<ObjectHandle> ResolveRowTarget(const PrefabNodeAddress& target, void* user) noexcept {
    using Out = Result<ObjectHandle>;
    const RowTargets& context = *static_cast<const RowTargets*>(user);
    const Span<const Guid> path = target.instancePath.View();
    const PrefabInstanceId id = path.IsEmpty()
                                    ? PrefabInstanceId{}
                                    : context.prefabs->FindInstanceByGuid(
                                          PrefabInstanceKey(context.levelInstance, path[0]));
    if (!id.IsValid()) {
        Log::Error(LogPrefabEditSession,
                   "Prefab {Prefab} reference row targets {Node}, which is not under an opened "
                   "nested instance",
                   context.asset.value, target.node);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto found = FindPrefabNode(*context.prefabs, id, path.Slice(1, path.Size() - 1), target.node);
    if (!found) {
        // 중첩 prefab에서 지운 노드다(놓기가 null과 PrefabReferenceToRemovedNode 진단으로 둔다).
        // 파괴 대기·파괴 요청 노드(Destroyed)도 지운 노드다(행 다시 잇기와 같다).
        if (found.Error() == ErrorCode::NotFound || found.Error() == ErrorCode::Destroyed) {
            return Out::Success(ObjectHandle{});
        }

        return Out::Failure(found.Error());
    }

    return found;
}

} // namespace

// 세션 내부 칸에 닿는 열기 함수들의 문이다.
struct PrefabEditOpenAccess {
    // archetype(구성 칸 없는 본문 원형)을 놓고 out의 대응표·Actor 목록을 채운다(out을 비우지 않고
    // asset도 두지 않는다 — 부르는 쪽 몫). 할당은 놓기 전에 끝낸다. options의 집합이 지운 노드와
    // 만들지 않은 추가 노드(null handle)는 대응표에 넣지 않고, 추가 Component(root가 아닌 추가
    // Object 노드)는 handle → NodeGuid를 넣는다(다시 저장해도 NodeGuid가 그대로 — 16.29.12절).
    // options.added는 PlacePrefabArchetype처럼 들어올 때 비우고 성공할 때만 채운다.
    static Result<void> PlaceBody(PrefabWorld& prefabs,
                                  const SharedPtr<const PrefabArchetype>& archetype,
                                  ObjectHandle level, PrefabEditSession& out,
                                  const PrefabPlaceOptions& options,
                                  AssetDiagnostic* failure) noexcept {
        if (options.added != nullptr) {
            options.added->Clear();
        }

        const AssetId asset = archetype ? archetype->Asset() : AssetId{};
        // 대응표 대상은 선언 subobject가 아니고 root가 아닌 노드다 — World 본문에서 root ⇔ Actor라
        // (저장이 Outer 없는 Actor만 root로 받고 World에는 Actor 아래 Actor가 없다) 저장이
        // NodeGuid를 묻는 노드와 같다.
        const usize nodeCount = archetype ? archetype->NodeInfo().Size() : 0;
        Array<ObjectHandle> nodes(prefabs.GetAllocator());
        Array<uint8> isRoot(prefabs.GetAllocator());
        Array<PrefabSpawnedNode> added(prefabs.GetAllocator());
        if (!nodes.TryResize(nodeCount) || !isRoot.TryResize(nodeCount)) {
            return OpenFail(failure, ErrorCode::OutOfMemory, asset);
        }

        const PrefabOverrideSet* set = options.overrides;
        const auto addedComponent = [&](usize index) noexcept {
            const PrefabAddedNode& node = set->added[index];
            return node.kind == PrefabAddedNodeKind::Object && node.parent != 0;
        };
        if (archetype) {
            for (const uint32 at : archetype->Roots()) {
                if (at < nodeCount) {
                    isRoot[at] = 1;
                }
            }

            usize mapped = 0;
            const Span<const PrefabNodeInfo> info = archetype->NodeInfo();
            for (usize index = 0; index < nodeCount; ++index) {
                if (info[index].kind == PrefabNodeKind::Object && isRoot[index] == 0) {
                    ++mapped;
                }
            }

            usize addedRoots = 0;
            for (usize index = 0; set != nullptr && index < set->added.Size(); ++index) {
                if (addedComponent(index)) {
                    ++mapped;
                } else if (set->added[index].kind == PrefabAddedNodeKind::Object) {
                    ++addedRoots;
                }
            }

            if (!out.nodes_.Reserve(out.nodes_.Count() + mapped) ||
                !out.actors_.TryReserve(out.actors_.Size() + archetype->Roots().Size() +
                                        addedRoots)) {
                return OpenFail(failure, ErrorCode::OutOfMemory, asset);
            }
        }

        PrefabPlaceOptions place = options;
        place.added = set != nullptr ? &added : nullptr;
        auto placed =
            PlacePrefabArchetype(prefabs, archetype, level, nodes.View(), failure, &place);
        if (!placed) {
            return Result<void>::Failure(placed.Error());
        }

        // 용량을 확보했으므로 아래는 실패하지 않는다.
        const Span<const PrefabNodeInfo> info = archetype->NodeInfo();
        for (usize index = 0; index < nodeCount; ++index) {
            if (info[index].kind == PrefabNodeKind::Object && isRoot[index] == 0 &&
                !nodes[index].IsNull()) {
                (void)out.nodes_.Insert(nodes[index], info[index].node);
            }
        }

        for (usize index = 0; index < added.Size(); ++index) {
            if (addedComponent(index) && !added[index].handle.IsNull()) {
                (void)out.nodes_.Insert(added[index].handle, added[index].node);
            }
        }

        (void)out.actors_.TryAppend(placed.Value().actors.View());
        if (options.added != nullptr) {
            *options.added = Move(added);
        }

        return Result<void>::Success();
    }

    // 이미 spawn한 중첩 인스턴스의 살아 있는 Actor를 파괴 요청한다(열기 실패 정리 — 15.29.4 4).
    static void DestroyNested(PrefabWorld& prefabs, const PrefabEditSession& out,
                              AssetId asset) noexcept {
        World& world = prefabs.GetWorld();
        for (const PrefabInstanceId id : out.nested_) {
            const PrefabInstanceRecord* record = prefabs.FindInstance(id);
            if (record == nullptr) {
                continue;
            }

            for (const ObjectHandle actor : record->actors) {
                if (world.IsPendingDestroy(actor)) {
                    continue;
                }

                if (auto destroyed = world.DestroyActor(actor); !destroyed) {
                    Log::Error(LogPrefabEditSession,
                               "Prefab {Prefab} open failed and could not destroy a nested "
                               "instance actor: {Error}",
                               asset.value, ErrorCodeName(destroyed.Error()));
                }
            }
        }
    }

    static Result<void> OpenVariant(const PrefabEditOpenInput& input,
                                    const PrefabArchetypeInput& copied, PrefabEditSession& out,
                                    AssetDiagnostic* failure) noexcept;

    static Result<void> OpenAsset(const PrefabEditOpenInput& input, PrefabEditSession& out,
                                  AssetDiagnostic* failure) noexcept;
};

// variant 편집 인스턴스를 연다(15.29.10절 PF6e2b — 기준 원형 공급, 추적 spawn, 세션 variant·base).
// 실패하면 World에 아무것도 남지 않는다(spawn은 편입 전 실패를 되돌린다).
Result<void> PrefabEditOpenAccess::OpenVariant(const PrefabEditOpenInput& input,
                                               const PrefabArchetypeInput& copied,
                                               PrefabEditSession& out,
                                               AssetDiagnostic* failure) noexcept {
    const AssetId asset = input.asset;
    const AssetId base = copied.base;
    PrefabLevelPlacements& placements = *input.placements;
    const PrefabPlacementArchetypes& archetypes = placements.Archetypes();
    auto source = archetypes.resolve(base, failure, archetypes.user);
    if (!source) {
        Log::Error(
            LogPrefabEditSession,
            "Prefab {Prefab} variant could not get the archetype of its base {Base}: {Error}",
            asset.value, base.value, ErrorCodeName(source.Error()));
        return OpenForward(failure, source.Error(), asset);
    }

    const SharedPtr<const PrefabArchetype>& archetype = source.Value().archetype;
    const AssetLease& lease = source.Value().lease;
    if (archetype.Get() == nullptr || archetype->Asset() != base ||
        (lease.IsValid() && lease.Asset() != base)) {
        Log::Error(LogPrefabEditSession,
                   "Prefab {Prefab} variant was supplied no archetype or another asset's archetype "
                   "for its base {Base}",
                   asset.value, base.value);
        return OpenFail(failure, ErrorCode::InvalidArgument, asset);
    }

    const PrefabOverrideSet& overrides = copied.overrides;
    SpawnPrefabParams params;
    params.level = input.level;
    params.instanceGuid = PrefabVariantEditGuid(asset);
    params.tracked = true;
    params.overrides = IsEmptyPrefabOverrideSet(overrides) ? nullptr : &overrides;
    params.issues = input.issues;
    // variant overrides는 인스턴스 밖 Entity를 가리킬 수 없다 — 지운 기준 노드를 가리키던 값은
    // 펼치기처럼 비우고 진단한다.
    params.clearUnmatchedEntities = true;
    PrefabWorld& prefabs = placements.Prefabs();

    // 추가 중첩이 있으면 기준 위에 층을 붙인 층 원형으로 spawn한다(15.29.15절).
    SharedPtr<const PrefabArchetype> layered;
    if (HasNestedInstance(overrides)) {
        auto made = MakePlacementLayeredArchetype(placements, archetype, overrides, failure);
        if (!made) {
            // 층 계약·뼈대·깊이 실패는 그 집합을 가진 variant 몫이다(게임 펼침과 같은 귀속 —
            // 15.29.19절). G 공급 실패는 G prefab 귀속 그대로 둔다.
            if (failure != nullptr && failure->asset == archetype->Asset()) {
                failure->asset = asset;
            }

            return OpenForward(failure, made.Error(), asset);
        }

        layered = Move(made.Value());
    }

    auto spawned = layered ? SpawnPrefabArchetype(prefabs, layered, params, {}, nullptr, failure)
                   : lease.IsValid()
                       ? SpawnPrefab(prefabs, lease, params, failure)
                       : SpawnPrefabArchetype(prefabs, archetype, params, {}, nullptr, failure);
    if (!spawned) {
        return OpenForward(failure, spawned.Error(), asset);
    }

    if (!spawned.Value().instance.IsValid()) {
        return OpenFail(failure, ErrorCode::InvalidArgument, asset);
    }

    out.variant_ = spawned.Value().instance;
    out.base_ = base;
    out.asset_ = asset;
    return Result<void>::Success();
}

Result<void> PrefabEditOpenAccess::OpenAsset(const PrefabEditOpenInput& input,
                                             PrefabEditSession& out,
                                             AssetDiagnostic* failure) noexcept {
    const AssetId asset = input.asset;
    if (input.set == nullptr || input.placements == nullptr || asset.IsNull() ||
        input.level.IsNull()) {
        Log::Error(LogPrefabEditSession,
                   "Prefab {Prefab} open needs a package set, placements, an asset and a level",
                   asset.value);
        return OpenFail(failure, ErrorCode::InvalidArgument, asset);
    }

    EditorPackageSet& set = *input.set;
    PrefabLevelPlacements& placements = *input.placements;
    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
    Allocator& allocator = prefabs.GetAllocator();

    // 편집 World·편집기 구성만 연다(Cooked 해석은 EditorOnly 칸을 빼서 다시 저장하면 잃는다).
    // 중첩·variant spawn 전에 본다(놓기 가드만으로는 중첩만 있는 prefab이 지나가고, 본문이 있으면
    // 중첩을 만든 뒤 거부해 파괴 대기만 남긴다).
    if (world.Kind() != WorldKind::Editor ||
        prefabs.Configuration() != ClassDefaultsConfiguration::Editor) {
        Log::Error(LogPrefabEditSession,
                   "Prefab {Prefab} opens for editing only in an editor world with the editor "
                   "configuration",
                   asset.value);
        return OpenFail(failure, ErrorCode::Unsupported, asset);
    }

    // 1. 패키지와 대표 PrefabAsset(빌린 동안 모양 검사와 입력 복사).
    ObjectHandle package;
    if (const EditorPackageInfo* info = set.Find(asset)) {
        package = info->package;
    } else {
        auto opened = set.Open(asset, nullptr, failure);
        if (!opened) {
            return OpenForward(failure, opened.Error(), asset);
        }

        package = opened.Value();
    }

    PrefabArchetypeInput copied(allocator);
    {
        ObjectRegistry& registry = set.Registry();
        const ObjectAccessContext access = set.Access();
        auto representative = registry.FindChild(access, package, StringView());
        if (!representative) {
            Log::Error(LogPrefabEditSession,
                       "Prefab {Prefab} package has no representative object: {Error}", asset.value,
                       ErrorCodeName(representative.Error()));
            return OpenFail(failure, representative.Error(), asset);
        }

        auto owner = registry.Resolve<Package>(access, package);
        if (!owner) {
            Log::Error(LogPrefabEditSession, "Prefab {Prefab} package could not be read: {Error}",
                       asset.value, ErrorCodeName(owner.Error()));
            return OpenFail(failure, owner.Error(), asset);
        }

        auto borrowed = registry.Resolve<PrefabAsset>(access, representative.Value());
        if (!borrowed) {
            if (borrowed.Error() == ErrorCode::TypeMismatch) {
                Log::Error(LogPrefabEditSession,
                           "Asset {Asset} is not a prefab; it cannot be opened for prefab editing",
                           asset.value);
                return OpenFail(failure, ErrorCode::TypeMismatch, asset,
                                AssetDiagnosticCode::TypeMismatch);
            }

            return OpenFail(failure, borrowed.Error(), asset);
        }

        auto ownerPointer = owner.Value().Get();
        if (!ownerPointer) {
            return OpenFail(failure, ownerPointer.Error(), asset);
        }

        auto assetPointer = borrowed.Value().Get();
        if (!assetPointer) {
            return OpenFail(failure, assetPointer.Error(), asset);
        }

        const PrefabAsset& value = *assetPointer.Value();
        if (auto valid =
                ValidatePrefabComposition(allocator, value, PrefabOverrideSource::Loaded, failure);
            !valid) {
            return OpenForward(failure, valid.Error(), asset);
        }

        if (auto made = CopyPrefabArchetypeInput(*ownerPointer.Value(), value, asset, ContentHash{},
                                                 copied, failure);
            !made) {
            return OpenForward(failure, made.Error(), asset);
        }
    }

    // 2. 추가 중첩(층 인스턴스)은 층 원형으로 연다(15.29.15절 — variant는 OpenVariant, 중첩은
    // SpawnPrefabPlacement가 만든다).
    // 3. variant(본문·nested 없음 — 모양 규칙): 기준 원형을 이 prefab의 overrides로 추적 spawn한다.
    if (!copied.base.IsNull()) {
        return OpenVariant(input, copied, out, failure);
    }

    auto levelInstance = world.GetLevelInstanceGuid(input.level);
    if (!levelInstance) {
        return OpenFail(failure, levelInstance.Error(), asset);
    }

    if (!out.nested_.TryReserve(copied.nested.Size())) {
        return OpenFail(failure, ErrorCode::OutOfMemory, asset);
    }

    auto fail = [&](ErrorCode error) noexcept {
        DestroyNested(prefabs, out, asset);
        out.Clear();
        return OpenForward(failure, error, asset);
    };

    // 4. 중첩 추적 spawn(저장 순서 — instanceGuid 순).
    for (const PrefabPlacement& nested : copied.nested) {
        auto spawned = SpawnPrefabPlacement(placements, input.level, nested, input.issues, failure);
        if (!spawned) {
            return fail(spawned.Error());
        }

        (void)out.nested_.TryPushBack(spawned.Value());
    }

    // 5. 본문(구성 칸을 뺀 본문만의 평범한 해석 — 캐시하지 않는다)과 행 채우기.
    if (copied.objectCount != 0) {
        PrefabArchetypeInput body(allocator);
        body.asset = asset;
        body.contentRevision = copied.contentRevision;
        body.objectCount = copied.objectCount;
        body.body = Move(copied.body);
        body.nodeInfo = Move(copied.nodeInfo);
        body.bodyTypes = Move(copied.bodyTypes);
        body.bodySubobjects = Move(copied.bodySubobjects);
        TypeRegistry& types = world.Objects().Types();
        auto key = ComputePrefabResolvedRevision(
            allocator, types, ClassDefaultsConfiguration::Editor,
            PrefabResolveKeyInput{body.contentRevision, body.objectCount, body.bodyTypes.View(),
                                  body.bodySubobjects.View()});
        if (!key) {
            return fail(key.Error());
        }

        body.resolvedRevision = key.Value();
        auto archetype = ResolvePrefabArchetype(
            allocator, types, ClassDefaultsConfiguration::Editor, Move(body), failure);
        if (!archetype) {
            return fail(archetype.Error());
        }

        RowTargets targets{&prefabs, levelInstance.Value(), asset};
        PrefabPlaceReferences references;
        references.rows = copied.crossReferences.View();
        references.resolve = &ResolveRowTarget;
        references.user = &targets;
        references.issues = input.issues;
        PrefabPlaceOptions options;
        options.references = &references;
        if (auto placed = PlaceBody(prefabs, archetype.Value(), input.level, out, options, failure);
            !placed) {
            return fail(placed.Error());
        }
    }

    out.asset_ = asset;
    return Result<void>::Success();
}

PrefabEditSession::PrefabEditSession(Allocator& allocator) noexcept
    : actors_(allocator), nodes_(allocator), nested_(allocator) {
}

Result<Guid> PrefabEditSession::NodeGuid(ObjectHandle node) noexcept {
    if (node.IsNull()) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    if (const Guid* found = nodes_.Find(node)) {
        return Result<Guid>::Success(*found);
    }

    auto issued = TryNewGuid();
    if (!issued) {
        return Result<Guid>::Failure(issued.Error());
    }

    if (auto inserted = nodes_.Insert(node, issued.Value()); !inserted) {
        return Result<Guid>::Failure(inserted.Error());
    }

    return issued;
}

PrefabNodeGuids PrefabEditSession::Guids() noexcept {
    return PrefabNodeGuids{&PrefabEditSession::Lookup, this};
}

void PrefabEditSession::Forget(ObjectHandle node) noexcept {
    (void)nodes_.Erase(node);
}

void PrefabEditSession::Clear() noexcept {
    asset_ = AssetId{};
    actors_.Clear();
    nodes_.Clear();
    nested_.Clear();
    variant_ = PrefabInstanceId{};
    base_ = AssetId{};
}

PrefabSaveInput PrefabEditSession::SaveInput(PrefabWorld& prefabs) noexcept {
    PrefabSaveInput input;
    input.roots = actors_.View();
    input.guids = Guids();
    input.prefabs = &prefabs;
    input.nested = nested_.View();
    input.variant = variant_;
    return input;
}

Result<Guid> PrefabEditSession::Lookup(ObjectHandle node, void* user) noexcept {
    return static_cast<PrefabEditSession*>(user)->NodeGuid(node);
}

Result<void> OpenPrefabForEditing(PrefabWorld& prefabs,
                                  const SharedPtr<const PrefabArchetype>& archetype,
                                  ObjectHandle level, PrefabEditSession& out,
                                  AssetDiagnostic* failure) noexcept {
    out.Clear();
    if (auto placed = PrefabEditOpenAccess::PlaceBody(prefabs, archetype, level, out,
                                                      PrefabPlaceOptions{}, failure);
        !placed) {
        out.Clear();
        return placed;
    }

    out.asset_ = archetype->Asset();
    return Result<void>::Success();
}

Result<void> OpenPrefabAssetForEditing(const PrefabEditOpenInput& input, PrefabEditSession& out,
                                       AssetDiagnostic* failure) noexcept {
    out.Clear();
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    return PrefabEditOpenAccess::OpenAsset(input, out, failure);
}

} // namespace rocks
