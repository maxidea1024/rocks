#include "PrefabExpandTestScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabInstance.h>
#include <World/LevelExpandedReference.generated.h>

// 주소 별칭 시험이다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절 PF7e2a): 원형의 별칭 해석(빈
// 경로·다른 노드는 찾지 않음, 같은 주소의 정상 노드가 먼저), 표 검증(정렬·중복·빈 경로·0·한도·
// variant·본문 없음·대상 없음), 펼친 원형의 층 접두 올리기(지운 대상·경로 한도 버림), 본문만 있는
// 해석 길, 내용 해시, spawn 적용(값·지우기·추가 노드 parent)과 두 주소 겹침, 정규화, 교차 행 대상.
using namespace rocks;
using world_fixture::PrefabLinkActor;
using world_fixture::SaveActor;
using world_fixture::SubobjectActor;

namespace prefab_alias_tests_file {

using namespace rocks::prefab_expand_test_support;

namespace {

// 별칭 옛 주소의 NodeGuid다(풀린 중첩 안 노드 — 이 prefab 본문에는 그 값의 노드가 없다).
constexpr Guid OldKeep{0x4f4c444b45000000ull, 1};
constexpr Guid OldOther{0x4f4c444f54000000ull, 2};
// 두 번째 배치의 instanceGuid다(층 집합이 별칭 대상을 지운다).
constexpr Guid RemovingPlacement{0x52454d4f56000000ull, 3};

PrefabNodeAlias AliasOf(Allocator& allocator, Span<const Guid> path, Guid from, Guid to) noexcept {
    PrefabNodeAlias alias(allocator);
    CHECK(alias.from.instancePath.TryAppend(path));
    alias.from.node = from;
    alias.to = to;
    return alias;
}

Result<SharedPtr<const PrefabArchetype>> ResolveAliasPlain(ExpandScene& scene,
                                                           UniquePtr<PrefabArchetypeInput> input,
                                                           AssetDiagnostic& failure) noexcept {
    if (input.Get() == nullptr) {
        CHECK(false);
        return Result<SharedPtr<const PrefabArchetype>>::Failure(ErrorCode::OutOfMemory);
    }

    return ResolvePrefabArchetype(scene.allocator, scene.types, scene.configuration, Move(*input),
                                  &failure);
}

// 경로 한도 길이의 경로다(원소마다 다른 Guid).
Array<Guid> AliasDeepPath(Allocator& allocator, usize length) noexcept {
    Array<Guid> path(allocator);
    for (usize step = 0; step < length; ++step) {
        CHECK(path.TryPushBack(Guid{0x4445455000000000ull, step + 1}));
    }

    return path;
}

// 별칭 시험 이벤트 Component를 actor에 더한다.
ObjectHandle AliasAuthorEvent(ExpandScene& scene, ObjectHandle actor, int32 total) noexcept {
    auto component = scene.source->AddComponent<world_fixture::PrefabEventComponent>(actor);
    CHECK(component);
    if (!component) {
        return ObjectHandle{};
    }

    CHECK(scene.source->With<world_fixture::PrefabEventComponent>(
        component.Value(),
        [total](world_fixture::PrefabEventComponent& value) noexcept { value.total = total; }));
    return component.Value();
}

int32 AliasTotalOf(World& world, ObjectHandle component) noexcept {
    auto total = world.With<world_fixture::PrefabEventComponent>(
        component, [](world_fixture::PrefabEventComponent& value) noexcept { return value.total; });
    CHECK(total);
    return total ? total.Value() : -1;
}

bool AliasHasIssue(Span<const PrefabOverrideIssue> issues, AssetDiagnosticCode code,
                   PrefabOverrideEntryKind kind, uint32 entry) noexcept {
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == code && issue.kind == kind && issue.entry == entry) {
            return true;
        }
    }

    return false;
}

bool AliasHasEntry(Span<const PrefabOverrideEntryRef> entries, PrefabOverrideEntryKind kind,
                   uint32 entry) noexcept {
    for (const PrefabOverrideEntryRef& ref : entries) {
        if (ref == PrefabOverrideEntryRef{kind, entry}) {
            return true;
        }
    }

    return false;
}

bool AliasSameAddress(const PrefabNodeAddress& address, Span<const Guid> path, Guid node) noexcept {
    if (!(address.node == node) || address.instancePath.Size() != path.Size()) {
        return false;
    }

    for (usize step = 0; step < path.Size(); ++step) {
        if (!(address.instancePath[step] == path[step])) {
            return false;
        }
    }

    return true;
}

// 별칭 장면이다: P(InnerAsset) 본문 = keep(score Base)·other(score Middle), 별칭은 시험마다 둔다.
struct AliasScene {
    explicit AliasScene(uint64 context) noexcept : scene(context) {
    }

    bool Ready() noexcept {
        if (!scene.Ready()) {
            return false;
        }

        keep = scene.Scored(BaseScore);
        other = scene.Scored(MiddleScore);
        return true;
    }

    Guid Keep() noexcept {
        return scene.NodeOf(keep);
    }

    Guid Other() noexcept {
        return scene.NodeOf(other);
    }

    // P 입력이다(aliases를 붙인다).
    UniquePtr<PrefabArchetypeInput> Inner(Span<const PrefabNodeAlias> aliases) noexcept {
        const ObjectHandle roots[] = {keep, other};
        auto input = scene.PlainInput(roots, InnerAsset);
        for (const PrefabNodeAlias& alias : aliases) {
            PrefabNodeAlias copy(scene.allocator);
            CHECK(copy.from.instancePath.TryAppend(alias.from.instancePath.View()));
            copy.from.node = alias.from.node;
            copy.to = alias.to;
            CHECK(input->aliases.TryPushBack(Move(copy)));
        }

        return input;
    }

    ExpandScene scene;
    ObjectHandle keep;
    ObjectHandle other;
};

} // namespace

// 본문만 있는 원형(16.32.6절 해석): 옛 주소 ([N], X)·([N, M], Y)가 별칭으로 본문 노드를 찾는다. 빈
// 경로 (X)·같은 경로의 다른 노드·다른 경로의 같은 노드는 찾지 않는다. NodeAddress는 정규 주소다.
TEST(PrefabAlias_PlainArchetypeResolves) {
    AliasScene alias(91);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const Guid first[] = {NestedFirst};
    const Guid deep[] = {NestedFirst, NestedInner};
    Array<PrefabNodeAlias> aliases(scene.allocator);
    REQUIRE(aliases.TryPushBack(AliasOf(scene.allocator, first, OldKeep, alias.Keep())));
    REQUIRE(aliases.TryPushBack(AliasOf(scene.allocator, deep, OldOther, alias.Other())));
    AssetDiagnostic failure;
    auto made = ResolveAliasPlain(scene, alias.Inner(aliases.View()), failure);
    REQUIRE(made);
    const PrefabArchetype& archetype = *made.Value();
    REQUIRE(archetype.Aliases().Size() == 2);
    auto keep = archetype.FindNode(alias.Keep());
    auto other = archetype.FindNode(alias.Other());
    REQUIRE(keep);
    REQUIRE(other);

    auto viaFirst = archetype.FindNode(Span<const Guid>(first, 1), OldKeep);
    auto viaDeep = archetype.FindNode(Span<const Guid>(deep, 2), OldOther);
    REQUIRE(viaFirst);
    REQUIRE(viaDeep);
    CHECK(viaFirst.Value() == keep.Value());
    CHECK(viaDeep.Value() == other.Value());

    // 빈 경로 요청은 별칭을 보지 않는다.
    CHECK(archetype.FindNode(OldKeep).Error() == ErrorCode::NotFound);
    // 같은 경로의 다른 노드·다른 경로의 같은 노드·접두만 같은 경로는 없다.
    CHECK(archetype.FindNode(Span<const Guid>(first, 1), OldOther).Error() == ErrorCode::NotFound);
    const Guid second[] = {NestedSecond};
    CHECK(archetype.FindNode(Span<const Guid>(second, 1), OldKeep).Error() == ErrorCode::NotFound);
    CHECK(archetype.FindNode(Span<const Guid>(deep, 2), OldKeep).Error() == ErrorCode::NotFound);
    // 정상 주소의 노드를 경로를 붙여 찾지 않는다.
    CHECK(archetype.FindNode(Span<const Guid>(first, 1), alias.Keep()).Error() ==
          ErrorCode::NotFound);

    PrefabNodeAddress address(scene.allocator);
    REQUIRE(archetype.NodeAddress(viaFirst.Value(), address));
    CHECK(AliasSameAddress(address, {}, alias.Keep()));
}

// 별칭 표 검증(16.32.6절): 정렬·중복·빈 경로·경로 원소 0·from 노드 0·to 0·경로 한도·별칭 수 한도·
// 본문 없는 prefab·variant는 CorruptData·CorruptPackage, 대상이 본문에 없으면 CorruptData·
// PrefabNodeTableMismatch다.
TEST(PrefabAlias_MalformedTablesRejected) {
    AliasScene alias(92);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const Guid first[] = {NestedFirst};
    const Guid second[] = {NestedSecond};
    const Guid empty[] = {Guid{}};
    const Guid keep = alias.Keep();
    auto rejected = [&](Span<const PrefabNodeAlias> aliases, AssetDiagnosticCode code) noexcept {
        AssetDiagnostic failure;
        auto made = ResolveAliasPlain(scene, alias.Inner(aliases), failure);
        CHECK(!made);
        if (made) {
            return;
        }

        CHECK(made.Error() == ErrorCode::CorruptData);
        CHECK(failure.code == code);
        CHECK(failure.asset == InnerAsset);
    };
    auto one = [&](Span<const Guid> path, Guid from, Guid to) noexcept {
        Array<PrefabNodeAlias> list(scene.allocator);
        CHECK(list.TryPushBack(AliasOf(scene.allocator, path, from, to)));
        return list;
    };

    {
        Array<PrefabNodeAlias> list(scene.allocator);
        REQUIRE(list.TryPushBack(AliasOf(scene.allocator, second, OldKeep, keep)));
        REQUIRE(list.TryPushBack(AliasOf(scene.allocator, first, OldKeep, keep)));
        rejected(list.View(), AssetDiagnosticCode::CorruptPackage);
    }

    {
        Array<PrefabNodeAlias> list(scene.allocator);
        REQUIRE(list.TryPushBack(AliasOf(scene.allocator, first, OldKeep, keep)));
        REQUIRE(list.TryPushBack(AliasOf(scene.allocator, first, OldKeep, alias.Other())));
        rejected(list.View(), AssetDiagnosticCode::CorruptPackage);
    }

    rejected(one({}, OldKeep, keep).View(), AssetDiagnosticCode::CorruptPackage);
    rejected(one(empty, OldKeep, keep).View(), AssetDiagnosticCode::CorruptPackage);
    rejected(one(first, Guid{}, keep).View(), AssetDiagnosticCode::CorruptPackage);
    rejected(one(first, OldKeep, Guid{}).View(), AssetDiagnosticCode::CorruptPackage);
    {
        const Array<Guid> tooDeep = AliasDeepPath(scene.allocator, MaxPrefabNestingDepth + 1);
        rejected(one(tooDeep.View(), OldKeep, keep).View(), AssetDiagnosticCode::CorruptPackage);
    }

    rejected(one(first, OldKeep, VanishedNode).View(),
             AssetDiagnosticCode::PrefabNodeTableMismatch);
    {
        // 한도 + 1개(정렬된 서로 다른 from).
        Array<PrefabNodeAlias> list(scene.allocator);
        REQUIRE(list.TryReserve(MaxPrefabNodeAliases + 1));
        for (uint32 index = 0; index <= MaxPrefabNodeAliases; ++index) {
            REQUIRE(list.TryPushBack(
                AliasOf(scene.allocator, first, Guid{OldKeep.high, uint64{index} + 1}, keep)));
        }

        rejected(list.View(), AssetDiagnosticCode::CorruptPackage);
    }

    // 본문 없는 prefab(노드 0 — 별칭이 가리킬 본문 노드가 없다).
    {
        auto input = scene.Composite(OuterAsset, 7);
        REQUIRE(input->aliases.TryPushBack(AliasOf(scene.allocator, first, OldKeep, keep)));
        AssetDiagnostic failure;
        auto made = ResolveAliasPlain(scene, Move(input), failure);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::CorruptData);
        CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
    }

    // variant(기준 있음 — 펼치기 길).
    {
        auto variant = scene.Composite(AssetB, 2);
        variant->base = AssetA;
        REQUIRE(variant->aliases.TryPushBack(AliasOf(scene.allocator, first, OldKeep, keep)));
        const ObjectHandle roots[] = {alias.keep};
        InputBuilder builder(scene, AssetB);
        builder.Add(Move(variant));
        builder.Add(scene.PlainInput(roots, AssetA));
        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        auto made = Resolve(scene, builder, out, failure);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::CorruptData);
        CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
        CHECK(failure.asset == AssetB);
    }
}

// 펼친 원형(16.32.6절): Outer가 P를 S로 중첩하면 [S] ++ 별칭이 P 노드로 해석된다. 층 집합이 대상을
// 지운 배치의 별칭은 없고, 올린 경로가 한도를 넘는 별칭은 버린다(P 원형에는 남는다).
TEST(PrefabAlias_ExpandedLayersReRooted) {
    AliasScene alias(93);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const Guid first[] = {NestedFirst};
    const Array<Guid> deep = AliasDeepPath(scene.allocator, MaxPrefabNestingDepth);
    Array<PrefabNodeAlias> aliases(scene.allocator);
    REQUIRE(aliases.TryPushBack(AliasOf(scene.allocator, first, OldKeep, alias.Keep())));
    REQUIRE(aliases.TryPushBack(AliasOf(scene.allocator, deep.View(), OldOther, alias.Other())));
    // 정렬: 깊은 경로 첫 원소(0x4445...)가 NestedFirst(0x4e45...)보다 앞이다.
    aliases.Sort([](const PrefabNodeAlias& left, const PrefabNodeAlias& right) noexcept {
        return PrefabNodeAliasLess(left, right);
    });

    auto outer = scene.Composite(OuterAsset, 5);
    REQUIRE(outer->nested.TryPushBack(scene.Nested(NestedSecond, InnerAsset)));
    PrefabPlacement removing = scene.Nested(RemovingPlacement, InnerAsset);
    SetBuilder set(scene.allocator);
    const uint32 kept = set.Archetype(alias.Keep());
    REQUIRE(set.set.removed.TryPushBack(kept));
    removing.overrides = Move(set.set);
    REQUIRE(outer->nested.TryPushBack(Move(removing)));
    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outer));
    builder.Add(alias.Inner(aliases.View()));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;

    const Guid secondPath[] = {NestedSecond};
    const Guid secondOld[] = {NestedSecond, NestedFirst};
    auto target = root.FindNode(Span<const Guid>(secondPath, 1), alias.Keep());
    auto viaAlias = root.FindNode(Span<const Guid>(secondOld, 2), OldKeep);
    REQUIRE(target);
    REQUIRE(viaAlias);
    CHECK(viaAlias.Value() == target.Value());

    // 대상을 지운 배치의 옛 주소는 고아다.
    const Guid removingOld[] = {RemovingPlacement, NestedFirst};
    CHECK(root.FindNode(Span<const Guid>(removingOld, 2), OldKeep).Error() == ErrorCode::NotFound);
    // 펼친 별칭은 [S, N] 하나다(깊은 별칭은 한도를 넘어 버리고, 지운 대상 별칭은 없다).
    REQUIRE(root.Aliases().Size() == 1);
    CHECK(AliasSameAddress(root.Aliases()[0].from, Span<const Guid>(secondOld, 2), OldKeep));
    CHECK(root.Aliases()[0].node == target.Value());

    // P 원형은 두 별칭을 모두 가진다(깊은 별칭도 해석된다).
    const PrefabArchetype* inner = nullptr;
    for (const SharedPtr<const PrefabArchetype>& resolved : out.resolved) {
        if (resolved->Asset() == InnerAsset) {
            inner = resolved.Get();
        }
    }

    REQUIRE(inner != nullptr);
    CHECK(inner->Aliases().Size() == 2);
    auto deepFound = inner->FindNode(deep.View(), OldOther);
    REQUIRE(deepFound);
    CHECK(inner->NodeInfo()[deepFound.Value()].node == alias.Other());
}

// 별칭은 정상 노드보다 뒤다(16.32.6절): Outer 본문 별칭 ([N], leaf) → 본문 Actor인데 Outer가
// Inner를 N으로 중첩해 ([N], leaf) 노드가 있으면 그 노드가 답이다.
TEST(PrefabAlias_NormalNodeFirst) {
    ExpandScene scene(94);
    REQUIRE(scene.Ready());
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const ObjectHandle body = scene.Scored(TopScore);
    const ObjectHandle innerRoots[] = {leaf};
    const ObjectHandle outerRoots[] = {body};
    const Guid first[] = {NestedFirst};
    auto outer = scene.PlainInput(outerRoots, OuterAsset);
    REQUIRE(outer->aliases.TryPushBack(
        AliasOf(scene.allocator, first, scene.NodeOf(leaf), scene.NodeOf(body))));
    REQUIRE(outer->nested.TryPushBack(scene.Nested(NestedFirst, InnerAsset)));
    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outer));
    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.NodeCount() == 2);
    auto found = root.FindNode(Span<const Guid>(first, 1), scene.NodeOf(leaf));
    REQUIRE(found);
    CHECK(root.NodePaths()[found.Value()] != 0);
    CHECK(root.NodeInfo()[found.Value()].node == scene.NodeOf(leaf));
    // 정상 노드에 가려진 별칭은 표에 없다 — 별칭 표를 쓰는 표지 옮기기·층 올리기가 정상 노드
    // 표지를 옮기지 않는다.
    CHECK(root.Aliases().IsEmpty());
}

// 합성 주소(16.32.6절): ([Q], AddressEntity([M], X))와 ([Q, M], X)는 주소 Entity가 같다. 대상이
// 같으면 둘 다 사슬로 두어 각자 찾고, 대상이 다르면 한 Entity가 두 노드로 풀리므로 거부한다.
TEST(PrefabAlias_ComposedKeysShareTarget) {
    AliasScene alias(97);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const Guid outerStep[] = {NestedFirst};
    const Guid both[] = {NestedFirst, NestedInner};
    const Guid innerStep[] = {NestedInner};
    const Guid composed = DerivePrefabAddressEntity(Span<const Guid>(innerStep, 1), OldKeep);
    REQUIRE(DerivePrefabAddressEntity(Span<const Guid>(outerStep, 1), composed) ==
            DerivePrefabAddressEntity(Span<const Guid>(both, 2), OldKeep));
    auto sorted = [&](Guid shortTo, Guid longTo) noexcept {
        Array<PrefabNodeAlias> list(scene.allocator);
        CHECK(list.TryPushBack(AliasOf(scene.allocator, outerStep, composed, shortTo)));
        CHECK(list.TryPushBack(AliasOf(scene.allocator, both, OldKeep, longTo)));
        algo::Sort(list.View(), &PrefabNodeAliasLess);
        return list;
    };

    {
        const Array<PrefabNodeAlias> list = sorted(alias.Keep(), alias.Keep());
        AssetDiagnostic failure;
        auto made = ResolveAliasPlain(scene, alias.Inner(list.View()), failure);
        REQUIRE(made);
        const PrefabArchetype& archetype = *made.Value();
        CHECK(archetype.Aliases().Size() == 2);
        auto keep = archetype.FindNode(alias.Keep());
        auto viaShort = archetype.FindNode(Span<const Guid>(outerStep, 1), composed);
        auto viaLong = archetype.FindNode(Span<const Guid>(both, 2), OldKeep);
        REQUIRE(keep);
        REQUIRE(viaShort);
        REQUIRE(viaLong);
        CHECK(viaShort.Value() == keep.Value());
        CHECK(viaLong.Value() == keep.Value());
        // 같은 열쇠라도 from이 다른 요청은 찾지 않는다.
        CHECK(archetype.FindNode(Span<const Guid>(both, 2), composed).Error() ==
              ErrorCode::NotFound);
    }

    {
        const Array<PrefabNodeAlias> list = sorted(alias.Keep(), alias.Other());
        AssetDiagnostic failure;
        auto made = ResolveAliasPlain(scene, alias.Inner(list.View()), failure);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
    }
}

// 본문만 있는 해석 길(16.32.6절): 구성 칸 없는 입력은 펼치기 없이 ResolvePrefabArchetype으로 가도
// 별칭을 싣는다. 패키지 복사(CopyPrefabArchetypeInput)도 별칭을 옮긴다.
TEST(PrefabAlias_BodyOnlyResolveCarriesAliases) {
    AliasScene alias(95);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const Guid first[] = {NestedFirst};
    Array<PrefabNodeAlias> aliases(scene.allocator);
    REQUIRE(aliases.TryPushBack(AliasOf(scene.allocator, first, OldKeep, alias.Keep())));
    auto input = alias.Inner(aliases.View());
    CHECK(!HasPrefabComposition(*input));
    InputBuilder builder(scene, InnerAsset);
    builder.Add(Move(input));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    CHECK(root.Aliases().Size() == 1);
    auto found = root.FindNode(Span<const Guid>(first, 1), OldKeep);
    REQUIRE(found);
    CHECK(root.NodeInfo()[found.Value()].node == alias.Keep());
}

// 내용 해시(16.32.6절): 별칭 없는 구성의 해시는 구성 없는 해시와 같고, 별칭을 더하면 바뀌며 별칭
// 값마다 다르다.
TEST(PrefabAlias_ContentRevisionCoversAliases) {
    ExpandScene scene(96);
    REQUIRE(scene.Ready());
    const uint8 body[] = {1, 2, 3};
    PrefabNodeInfo info;
    info.node = OldKeep;
    const Span<const uint8> bodyView(body, 3);
    const Span<const PrefabNodeInfo> nodeView(&info, 1);
    const ContentHash plain = ComputePrefabContentRevision(bodyView, nodeView);
    auto none =
        ComputePrefabContentRevision(scene.names, bodyView, nodeView, PrefabCompositionView{});
    REQUIRE(none);
    CHECK(none.Value() == plain);

    const Guid first[] = {NestedFirst};
    PrefabNodeAlias one[] = {AliasOf(scene.allocator, first, OldOther, OldKeep)};
    PrefabCompositionView aliased;
    aliased.aliases = Span<const PrefabNodeAlias>(one, 1);
    auto withAlias = ComputePrefabContentRevision(scene.names, bodyView, nodeView, aliased);
    REQUIRE(withAlias);
    CHECK(!(withAlias.Value() == plain));

    PrefabNodeAlias changed[] = {AliasOf(scene.allocator, first, OldKeep, OldKeep)};
    aliased.aliases = Span<const PrefabNodeAlias>(changed, 1);
    auto otherAlias = ComputePrefabContentRevision(scene.names, bodyView, nodeView, aliased);
    REQUIRE(otherAlias);
    CHECK(!(otherAlias.Value() == withAlias.Value()));
}

// spawn 적용(16.32.6절): 옛 주소의 값·삭제·추가 노드 parent가 별칭 대상에 적용된다(진단 없음).
TEST(PrefabAlias_SpawnAppliesOldAddresses) {
    AliasScene alias(97);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const ObjectHandle third = scene.Scored(BaseScore);
    const ObjectHandle donor = scene.Scored(TopScore);
    auto donorRecord = scene.Record(donor);
    REQUIRE(donorRecord);
    const ObjectHandle holder = scene.Scored(0);
    auto eventRecord = scene.Record(AliasAuthorEvent(scene, holder, AddedScore));
    REQUIRE(eventRecord);
    const Guid first[] = {NestedFirst};
    Array<PrefabNodeAlias> aliases(scene.allocator);
    REQUIRE(aliases.TryPushBack(AliasOf(scene.allocator, first, OldKeep, alias.Keep())));
    REQUIRE(aliases.TryPushBack(AliasOf(scene.allocator, first, OldOther, alias.Other())));
    aliases.Sort([](const PrefabNodeAlias& left, const PrefabNodeAlias& right) noexcept {
        return PrefabNodeAliasLess(left, right);
    });
    const ObjectHandle roots[] = {alias.keep, alias.other, third};
    auto input = scene.PlainInput(roots, InnerAsset);
    REQUIRE(input.Get() != nullptr);
    input->aliases = Move(aliases);
    AssetDiagnostic failure;
    auto made = ResolveAliasPlain(scene, Move(input), failure);
    REQUIRE(made);
    const SharedPtr<const PrefabArchetype> archetype = made.Value();

    SetBuilder set(scene.allocator);
    const uint32 keepAddress = set.ArchetypeAt(first, OldKeep);
    const uint32 otherAddress = set.ArchetypeAt(first, OldOther);
    REQUIRE(set.set.removed.TryPushBack(otherAddress));
    set.ValueFrom(donorRecord.Value().View(), keepAddress, FieldOf<SaveActor>("score"));
    REQUIRE(set.Add(PrefabAddedNodeKind::Object, keepAddress,
                    GeneratedType<world_fixture::PrefabEventComponent>::Id(), scene.Intern("Extra"),
                    AddedComponent,
                    GeneratedType<world_fixture::PrefabEventComponent>::Schema().version,
                    eventRecord.Value().View()) != 0);
    set.Version(VersionOf<SaveActor>());
    set.Sort();

    Array<PrefabOverrideIssue> issues(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    ObjectHandle nodes[3];
    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.overrides = &set.set;
    params.issues = &issues;
    params.tracked = true;
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params,
                                        Span<ObjectHandle>(nodes, 3), &added);
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    auto keep = archetype->FindNode(alias.Keep());
    auto other = archetype->FindNode(alias.Other());
    REQUIRE(keep);
    REQUIRE(other);
    CHECK(scene.ScoreOf(nodes[keep.Value()]) == TopScore);
    CHECK(nodes[other.Value()].IsNull());
    REQUIRE(added.Size() == 1);
    REQUIRE(!added[0].handle.IsNull());
    CHECK(AliasTotalOf(*scene.target, added[0].handle) == AddedScore);
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(spawned.Value().instance);
    REQUIRE(record != nullptr);
    CHECK(record->unapplied.IsEmpty());
}

// 두 주소가 한 노드로 풀림(16.32.6절): 뒤 주소의 값·삭제·그 주소를 parent로 둔 추가 노드는 적용하지
// 않고 PrefabAliasCollision 진단과 unapplied에 남는다. 앞 주소 값은 적용한다.
TEST(PrefabAlias_SpawnCollisionUnapplied) {
    AliasScene alias(98);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const ObjectHandle middleDonor = scene.Scored(MiddleScore);
    const ObjectHandle topDonor = scene.Scored(TopScore);
    auto middleRecord = scene.Record(middleDonor);
    auto topRecord = scene.Record(topDonor);
    REQUIRE(middleRecord);
    REQUIRE(topRecord);
    const ObjectHandle holder = scene.Scored(0);
    auto eventRecord = scene.Record(AliasAuthorEvent(scene, holder, AddedScore));
    REQUIRE(eventRecord);
    const Guid first[] = {NestedFirst};
    Array<PrefabNodeAlias> aliases(scene.allocator);
    REQUIRE(aliases.TryPushBack(AliasOf(scene.allocator, first, OldKeep, alias.Keep())));
    REQUIRE(aliases.TryPushBack(AliasOf(scene.allocator, first, OldOther, alias.Other())));
    aliases.Sort([](const PrefabNodeAlias& left, const PrefabNodeAlias& right) noexcept {
        return PrefabNodeAliasLess(left, right);
    });
    AssetDiagnostic failure;
    auto made = ResolveAliasPlain(scene, alias.Inner(aliases.View()), failure);
    REQUIRE(made);
    const SharedPtr<const PrefabArchetype> archetype = made.Value();

    SetBuilder set(scene.allocator);
    const uint32 keepAddress = set.ArchetypeAt({}, alias.Keep());
    const uint32 keepOld = set.ArchetypeAt(first, OldKeep);
    set.ArchetypeAt({}, alias.Other());
    const uint32 otherOld = set.ArchetypeAt(first, OldOther);
    REQUIRE(set.set.removed.TryPushBack(otherOld));
    set.ValueFrom(middleRecord.Value().View(), keepAddress, FieldOf<SaveActor>("score"));
    set.ValueFrom(topRecord.Value().View(), keepOld, FieldOf<SaveActor>("score"));
    REQUIRE(set.Add(PrefabAddedNodeKind::Object, keepOld,
                    GeneratedType<world_fixture::PrefabEventComponent>::Id(), scene.Intern("Extra"),
                    AddedComponent,
                    GeneratedType<world_fixture::PrefabEventComponent>::Schema().version,
                    eventRecord.Value().View()) != 0);
    set.Version(VersionOf<SaveActor>());
    set.Sort();

    Array<PrefabOverrideIssue> issues(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    ObjectHandle nodes[2];
    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.overrides = &set.set;
    params.issues = &issues;
    params.tracked = true;
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params,
                                        Span<ObjectHandle>(nodes, 2), &added);
    REQUIRE(spawned);
    using Code = AssetDiagnosticCode;
    using Kind = PrefabOverrideEntryKind;
    // 값 항목은 주소 순이다(앞 주소 값 0, 뒤 주소 값 1).
    CHECK(AliasHasIssue(issues.View(), Code::PrefabAliasCollision, Kind::Value, 1));
    CHECK(AliasHasIssue(issues.View(), Code::PrefabAliasCollision, Kind::Removed, 0));
    CHECK(AliasHasIssue(issues.View(), Code::PrefabAliasCollision, Kind::Added, 0));
    CHECK(!AliasHasIssue(issues.View(), Code::PrefabAliasCollision, Kind::Value, 0));
    auto keep = archetype->FindNode(alias.Keep());
    auto other = archetype->FindNode(alias.Other());
    REQUIRE(keep);
    REQUIRE(other);
    CHECK(scene.ScoreOf(nodes[keep.Value()]) == MiddleScore);
    CHECK(!nodes[other.Value()].IsNull());
    REQUIRE(added.Size() == 1);
    CHECK(added[0].handle.IsNull());
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(spawned.Value().instance);
    REQUIRE(record != nullptr);
    CHECK(AliasHasEntry(record->unapplied.View(), Kind::Value, 1));
    CHECK(AliasHasEntry(record->unapplied.View(), Kind::Removed, 0));
    CHECK(AliasHasEntry(record->unapplied.View(), Kind::Added, 0));
    CHECK(!AliasHasEntry(record->unapplied.View(), Kind::Value, 0));
}

// 정규화(16.32.6절): 옛 주소가 정규 주소가 되고 고아·정상 주소·추가 노드 주소와 항목은 그대로다.
// 두 주소가 한 노드면 InvalidArgument·PrefabAliasCollision이고 out은 빈 집합, 별칭 없는 원형은
// 그대로 복사한다.
TEST(PrefabAlias_CanonicalizeOverrideSet) {
    AliasScene alias(99);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const ObjectHandle donor = scene.Scored(TopScore);
    auto donorRecord = scene.Record(donor);
    REQUIRE(donorRecord);
    const Guid first[] = {NestedFirst};
    const Guid second[] = {NestedSecond};
    Array<PrefabNodeAlias> aliases(scene.allocator);
    REQUIRE(aliases.TryPushBack(AliasOf(scene.allocator, first, OldKeep, alias.Keep())));
    AssetDiagnostic failure;
    auto made = ResolveAliasPlain(scene, alias.Inner(aliases.View()), failure);
    REQUIRE(made);
    const PrefabArchetype& archetype = *made.Value();

    SetBuilder set(scene.allocator);
    const uint32 old = set.ArchetypeAt(first, OldKeep);
    set.ArchetypeAt(second, VanishedNode);
    set.ArchetypeAt({}, alias.Other());
    set.ValueFrom(donorRecord.Value().View(), old, FieldOf<SaveActor>("score"));
    REQUIRE(set.Add(PrefabAddedNodeKind::Object, 0, GeneratedType<SaveActor>::Id(), Name{},
                    AddedActor, GeneratedType<SaveActor>::Schema().version) != 0);
    set.Version(VersionOf<SaveActor>());
    set.Sort();

    PrefabOverrideSet canonical(scene.allocator);
    REQUIRE(CanonicalizePrefabOverrideSet(archetype, set.set, canonical));
    REQUIRE(canonical.addresses.Size() == 4);
    CHECK(canonical.archetypeNodes == 3);
    CHECK(AliasSameAddress(canonical.addresses[0], {}, alias.Keep()));
    CHECK(AliasSameAddress(canonical.addresses[1], second, VanishedNode));
    CHECK(AliasSameAddress(canonical.addresses[2], {}, alias.Other()));
    CHECK(AliasSameAddress(canonical.addresses[3], {}, AddedActor));
    REQUIRE(canonical.values.Size() == 1);
    CHECK(canonical.values[0].address == old);
    CHECK(canonical.added.Size() == 1);
    CHECK(ValidatePrefabOverrideSet(scene.allocator, canonical, PrefabOverrideSource::Caller));

    // 두 주소 → 한 노드.
    SetBuilder clash(scene.allocator);
    clash.ArchetypeAt({}, alias.Keep());
    clash.ArchetypeAt(first, OldKeep);
    PrefabOverrideSet refused(scene.allocator);
    AssetDiagnostic collision;
    auto collided = CanonicalizePrefabOverrideSet(archetype, clash.set, refused, &collision);
    REQUIRE(!collided);
    CHECK(collided.Error() == ErrorCode::InvalidArgument);
    CHECK(collision.code == AssetDiagnosticCode::PrefabAliasCollision);
    CHECK(refused.addresses.IsEmpty());

    // collided를 주면 거부하지 않고 뒤 주소를 그대로 두고 표시한다(수집 carry가 그 항목을 버린다).
    Array<uint8> marks(scene.allocator);
    PrefabOverrideSet kept(scene.allocator);
    REQUIRE(CanonicalizePrefabOverrideSet(archetype, clash.set, kept, nullptr, &marks));
    REQUIRE(marks.Size() == 2);
    CHECK(marks[0] == 0);
    CHECK(marks[1] == 1);
    REQUIRE(kept.addresses.Size() == 2);
    CHECK(AliasSameAddress(kept.addresses[0], {}, alias.Keep()));
    CHECK(AliasSameAddress(kept.addresses[1], first, OldKeep));

    // 별칭 없는 원형은 그대로다(옛 주소는 고아로 남는다).
    auto plain = ResolveAliasPlain(scene, alias.Inner({}), failure);
    REQUIRE(plain);
    PrefabOverrideSet copied(scene.allocator);
    REQUIRE(CanonicalizePrefabOverrideSet(*plain.Value(), set.set, copied));
    REQUIRE(copied.addresses.Size() == 4);
    CHECK(AliasSameAddress(copied.addresses[0], first, OldKeep));
}

// 교차 행 대상(16.32.6절): Outer 본문 link의 weak 행이 중첩 P [S]의 선언 subobject 옛 주소 [S, N]
// ++ PrefabSubobjectNodeGuid(X, id)를 가리키면 펼친 별칭으로 P의 그 subobject 노드에 이어진다.
TEST(PrefabAlias_CrossReferenceFollowsAlias) {
    ExpandScene scene(100);
    REQUIRE(scene.Ready());
    const ObjectHandle owner = scene.Author<SubobjectActor>();
    const ObjectHandle link = scene.Author<PrefabLinkActor>();
    const ObjectHandle innerRoots[] = {owner};
    const ObjectHandle outerRoots[] = {link};
    auto inner = scene.PlainInput(innerRoots, InnerAsset);
    REQUIRE(inner.Get() != nullptr);
    Guid declared{};
    Guid subobject{};
    for (const PrefabNodeInfo& info : inner->nodeInfo) {
        if (info.kind == PrefabNodeKind::ClassSubobject) {
            declared = info.node;
            subobject = info.subobject;
        }
    }

    REQUIRE(declared != Guid{});
    const Guid oldDeclared = PrefabSubobjectNodeGuid(OldKeep, subobject);
    const Guid first[] = {NestedFirst};
    REQUIRE(inner->aliases.TryPushBack(AliasOf(scene.allocator, first, oldDeclared, declared)));

    auto outer = scene.PlainInput(outerRoots, OuterAsset);
    REQUIRE(outer->nested.TryPushBack(scene.Nested(NestedSecond, InnerAsset)));
    PrefabCrossReference row(scene.allocator);
    row.referrer = 0;
    row.target.node = oldDeclared;
    const Guid oldPath[] = {NestedSecond, NestedFirst};
    REQUIRE(row.target.instancePath.TryAppend(Span<const Guid>(oldPath, 2)));
    LevelExpandedReferenceStep step;
    step.field = FieldOf<PrefabLinkActor>("weak");
    REQUIRE(row.path.TryPushBack(step));
    REQUIRE(outer->crossReferences.TryPushBack(Move(row)));

    InputBuilder builder(scene, OuterAsset);
    builder.Add(Move(outer));
    builder.Add(Move(inner));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    CHECK(root.ResolveIssues().IsEmpty());
    const Guid secondPath[] = {NestedSecond};
    auto target = root.FindNode(Span<const Guid>(secondPath, 1), declared);
    auto self = root.FindNode(scene.NodeOf(link));
    REQUIRE(target);
    REQUIRE(self);

    Array<ObjectHandle> spawned(scene.allocator);
    REQUIRE(spawned.TryResize(root.NodeCount()));
    auto made = scene.Spawn(out.root, spawned.View());
    REQUIRE(made);
    auto weak = scene.target->With<PrefabLinkActor>(
        spawned[self.Value()], [](PrefabLinkActor& value) noexcept { return value.weak.Handle(); });
    REQUIRE(weak);
    CHECK(weak.Value() == spawned[target.Value()]);
}

} // namespace prefab_alias_tests_file
