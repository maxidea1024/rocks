#include "PrefabExpandTestScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Prefab/PrefabAlias.h>

// 접두 별칭 시험이다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.12·16.33.13절 PF7e3c1): 펼친
// 원형의 접두 별칭 해석(직접·두 번 이음·바꾼 뒤 노드 별칭·가장 긴 from·경로 한도), 표 검증(짧은
// from·빈 Guid·빈 to·정렬·variant), 사슬 남기기(노드 별칭·다른 접두 별칭으로 이어짐, 끊긴 별칭
// 버림), 같은 from에 다른 to, 층 접두 올리기, 정규화·충돌, 내용 해시, 옛 경로 넓히기.
using namespace rocks;

namespace prefab_path_alias_tests_file {

using namespace rocks::prefab_expand_test_support;

namespace {

// 옛 경로 원소다(한 층 풀기 전 중첩 N과 그 직속 층 M — 이 prefab에는 그 값의 중첩이 없다).
constexpr Guid PathOldNested{0x504f4c444e000000ull, 1};
constexpr Guid PathOldLayer{0x504f4c444d000000ull, 2};
// 두 번 이은 별칭의 둘째 옛 층이다.
constexpr Guid PathOldDeep{0x504f4c4444000000ull, 3};
// 뒤에 완전히 풀린 M'이다(경로 행은 없고 노드 별칭 from 머리로만 남는다).
constexpr Guid PathUnpackedLayer{0x50554e504b000000ull, 6};
// 사슬 앞 고리의 옛 경로 원소다([P, Q] → N).
constexpr Guid PathOuterOld{0x504f55544f000000ull, 7};
constexpr Guid PathOuterLayer{0x504f55544c000000ull, 8};
// 이어지지 않는 별칭의 옛 경로 원소다.
constexpr Guid PathLoose{0x504c4f4f53000000ull, 9};
// 옛 노드 별칭 NodeGuid다(Inner 안 풀린 중첩의 노드).
constexpr Guid PathOldNode{0x504f4c444f000000ull, 4};
// Mid가 Outer를 두는 중첩 NodeGuid다(층 올리기 시험).
constexpr Guid PathMidNested{0x504d49444e000000ull, 5};

PrefabPathAlias PathAliasOf(Allocator& allocator, Span<const Guid> from, Guid to) noexcept {
    PrefabPathAlias alias(allocator);
    CHECK(alias.from.TryAppend(from));
    alias.to = to;
    return alias;
}

// 장면: Inner 본문 = keep(score Base). Outer = Inner 중첩 NestedFirst·NestedSecond(본문 없음).
struct PathAliasScene {
    explicit PathAliasScene(uint64 context) noexcept : scene(context) {
    }

    bool Ready() noexcept {
        if (!scene.Ready()) {
            return false;
        }

        keep = scene.Scored(BaseScore);
        return true;
    }

    UniquePtr<PrefabArchetypeInput> Inner(bool nodeAlias = false) noexcept {
        const ObjectHandle roots[] = {keep};
        auto input = scene.PlainInput(roots, InnerAsset);
        if (nodeAlias) {
            PrefabNodeAlias alias(scene.allocator);
            CHECK(alias.from.instancePath.TryPushBack(NestedInner));
            alias.from.node = PathOldNode;
            alias.to = scene.NodeOf(keep);
            CHECK(input->aliases.TryPushBack(Move(alias)));
        }

        return input;
    }

    UniquePtr<PrefabArchetypeInput> Outer(Span<const PrefabPathAlias> aliases) noexcept {
        auto outer = scene.Composite(OuterAsset, 5);
        CHECK(outer->nested.TryPushBack(scene.Nested(NestedFirst, InnerAsset)));
        CHECK(outer->nested.TryPushBack(scene.Nested(NestedSecond, InnerAsset, NestedOffset)));
        for (const PrefabPathAlias& alias : aliases) {
            CHECK(outer->pathAliases.TryPushBack(
                PathAliasOf(scene.allocator, alias.from.View(), alias.to)));
        }

        return outer;
    }

    Result<void> Resolve(Span<const PrefabPathAlias> aliases, PrefabResolveOutput& out,
                         AssetDiagnostic& failure, bool nodeAlias = false) noexcept {
        InputBuilder builder(scene, OuterAsset);
        builder.Add(Outer(aliases));
        builder.Add(Inner(nodeAlias));
        return prefab_expand_test_support::Resolve(scene, builder, out, failure);
    }

    ExpandScene scene;
    ObjectHandle keep;
};

// 경로 한도 + 1 길이의 경로다.
Array<Guid> PathTooDeep(Allocator& allocator) noexcept {
    Array<Guid> path(allocator);
    for (usize step = 0; step <= MaxPrefabNestingDepth; ++step) {
        CHECK(path.TryPushBack(Guid{0x5044454550000000ull, step + 1}));
    }

    return path;
}

// 옛 경로를 모은다(VisitPrefabAliasSources 방문).
Result<void> CollectPathSource(Span<const Guid> oldPath, void* user) noexcept {
    auto& out = *static_cast<Array<Array<Guid>>*>(user);
    Array<Guid> copy(out.GetAllocator());
    if (!copy.TryAppend(oldPath) || !out.TryPushBack(Move(copy))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// issues 가운데 code·kind인 진단 수다.
usize PathIssueCount(Span<const PrefabOverrideIssue> issues, AssetDiagnosticCode code,
                     PrefabOverrideEntryKind kind) noexcept {
    usize count = 0;
    for (const PrefabOverrideIssue& issue : issues) {
        count += issue.code == code && issue.kind == kind ? 1 : 0;
    }

    return count;
}

bool PathSameAddress(const PrefabNodeAddress& address, Span<const Guid> path, Guid node) noexcept {
    return address.node == node && SamePrefabInstancePath(address.instancePath.View(), path);
}

bool PathListHas(const Array<Array<Guid>>& list, Span<const Guid> path) noexcept {
    for (const Array<Guid>& entry : list) {
        if (SamePrefabInstancePath(entry.View(), path)) {
            return true;
        }
    }

    return false;
}

} // namespace

// 해석(16.33.12절): 옛 주소 ([N, M], keep)는 접두 별칭 [N, M] → [NestedSecond]로 바뀌어
// ([NestedSecond], keep) 노드를 찾는다. 별칭 from보다 짧은 경로·다른 노드는 찾지 않고 정규 주소는
// 그대로다. 경로 한도를 넘는 요청은 NotFound다.
TEST(PrefabPathAlias_ExpandedResolves) {
    PathAliasScene alias(201);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const Guid from[] = {PathOldNested, PathOldLayer};
    const PrefabPathAlias aliases[] = {PathAliasOf(scene.allocator, from, NestedSecond)};
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(alias.Resolve(Span<const PrefabPathAlias>(aliases, 1), out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.PathAliases().Size() == 1);
    const Guid keep = scene.NodeOf(alias.keep);
    const Guid second[] = {NestedSecond};
    auto target = root.FindNode(Span<const Guid>(second, 1), keep);
    auto viaAlias = root.FindNode(Span<const Guid>(from, 2), keep);
    REQUIRE(target);
    REQUIRE(viaAlias);
    CHECK(viaAlias.Value() == target.Value());

    PrefabNodeAddress address(scene.allocator);
    REQUIRE(root.NodeAddress(viaAlias.Value(), address));
    CHECK(SamePrefabInstancePath(address.instancePath.View(), Span<const Guid>(second, 1)));

    const Guid shortPath[] = {PathOldNested};
    CHECK(root.FindNode(Span<const Guid>(shortPath, 1), keep).Error() == ErrorCode::NotFound);
    CHECK(root.FindNode(Span<const Guid>(from, 2), VanishedNode).Error() == ErrorCode::NotFound);
    const Guid first[] = {NestedFirst};
    auto firstFound = root.FindNode(Span<const Guid>(first, 1), keep);
    REQUIRE(firstFound);
    CHECK(firstFound.Value() != target.Value());
    const Array<Guid> tooDeep = PathTooDeep(scene.allocator);
    CHECK(root.FindNode(tooDeep.View(), keep).Error() == ErrorCode::NotFound);
}

// 두 번 이음과 노드 별칭(16.33.12절 해석 되풀이): [N, M] → [NestedFirst]와 [NestedFirst, D] →
// [NestedSecond]를 차례로 거쳐 ([N, M, D], keep)이 ([NestedSecond], keep)이 된다. 바꾼 경로
// ([NestedFirst, NestedInner], 옛 노드)는 Inner의 노드 별칭(올린 [NestedFirst, NestedInner])으로
// 찾는다.
TEST(PrefabPathAlias_ChainsAndNodeAlias) {
    PathAliasScene alias(202);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const Guid outerFrom[] = {PathOldNested, PathOldLayer};
    const Guid deepFrom[] = {NestedFirst, PathOldDeep};
    PrefabPathAlias aliases[] = {PathAliasOf(scene.allocator, outerFrom, NestedFirst),
                                 PathAliasOf(scene.allocator, deepFrom, NestedSecond)};
    algo::Sort(Span<PrefabPathAlias>(aliases, 2), &PrefabPathAliasLess);
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(alias.Resolve(Span<const PrefabPathAlias>(aliases, 2), out, failure, true));
    const PrefabArchetype& root = *out.root;
    const Guid keep = scene.NodeOf(alias.keep);
    const Guid second[] = {NestedSecond};
    const Guid first[] = {NestedFirst};
    auto secondKeep = root.FindNode(Span<const Guid>(second, 1), keep);
    auto firstKeep = root.FindNode(Span<const Guid>(first, 1), keep);
    REQUIRE(secondKeep);
    REQUIRE(firstKeep);

    const Guid chained[] = {PathOldNested, PathOldLayer, PathOldDeep};
    auto viaChain = root.FindNode(Span<const Guid>(chained, 3), keep);
    REQUIRE(viaChain);
    CHECK(viaChain.Value() == secondKeep.Value());

    const Guid nodeAliasPath[] = {PathOldNested, PathOldLayer, NestedInner};
    auto viaNodeAlias = root.FindNode(Span<const Guid>(nodeAliasPath, 3), PathOldNode);
    REQUIRE(viaNodeAlias);
    CHECK(viaNodeAlias.Value() == firstKeep.Value());
}

// 층 올리기(16.33.12절 펼치기): Mid가 Outer를 PathMidNested로 중첩하면 Outer의 접두 별칭이
// [PathMidNested] ++ from → [PathMidNested, to]로 올라간다.
TEST(PrefabPathAlias_RaisedThroughLayers) {
    PathAliasScene alias(203);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const Guid from[] = {PathOldNested, PathOldLayer};
    const PrefabPathAlias aliases[] = {PathAliasOf(scene.allocator, from, NestedSecond)};
    auto mid = scene.Composite(MidAsset, 6);
    REQUIRE(mid->nested.TryPushBack(scene.Nested(PathMidNested, OuterAsset)));
    InputBuilder builder(scene, MidAsset);
    builder.Add(Move(mid));
    builder.Add(alias.Outer(Span<const PrefabPathAlias>(aliases, 1)));
    builder.Add(alias.Inner());
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.PathAliases().Size() == 1);
    CHECK(root.PathAliases()[0].from.Size() == 3);
    const Guid keep = scene.NodeOf(alias.keep);
    const Guid target[] = {PathMidNested, NestedSecond};
    const Guid old[] = {PathMidNested, PathOldNested, PathOldLayer};
    auto found = root.FindNode(Span<const Guid>(target, 2), keep);
    auto viaAlias = root.FindNode(Span<const Guid>(old, 3), keep);
    REQUIRE(found);
    REQUIRE(viaAlias);
    CHECK(viaAlias.Value() == found.Value());

    // 옛 경로 넓히기: 대상 경로 [PathMidNested, NestedSecond]로 풀리는 옛 경로는 올린 from이다.
    Array<Array<Guid>> sources(scene.allocator);
    REQUIRE(
        VisitPrefabAliasSources(root, Span<const Guid>(target, 2), &CollectPathSource, &sources));
    REQUIRE(sources.Size() == 1);
    CHECK(PathListHas(sources, Span<const Guid>(old, 3)));
}

// 옛 경로 넓히기(16.33.12절 명시 표지): 두 번 이은 별칭이면 [NestedSecond, X]로 풀리는 옛 경로는
// [NestedFirst, D, X]와 [N, M, D, X] 둘이다. 접두가 대상이 아닌 경로는 넓히지 않는다.
TEST(PrefabPathAlias_VisitSourcesExpandsChains) {
    PathAliasScene alias(204);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const Guid outerFrom[] = {PathOldNested, PathOldLayer};
    const Guid deepFrom[] = {NestedFirst, PathOldDeep};
    PrefabPathAlias aliases[] = {PathAliasOf(scene.allocator, outerFrom, NestedFirst),
                                 PathAliasOf(scene.allocator, deepFrom, NestedSecond)};
    algo::Sort(Span<PrefabPathAlias>(aliases, 2), &PrefabPathAliasLess);
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(alias.Resolve(Span<const PrefabPathAlias>(aliases, 2), out, failure));
    const PrefabArchetype& root = *out.root;
    const Guid path[] = {NestedSecond, NestedInner};
    Array<Array<Guid>> sources(scene.allocator);
    REQUIRE(VisitPrefabAliasSources(root, Span<const Guid>(path, 2), &CollectPathSource, &sources));
    const Guid once[] = {NestedFirst, PathOldDeep, NestedInner};
    const Guid twice[] = {PathOldNested, PathOldLayer, PathOldDeep, NestedInner};
    CHECK(sources.Size() == 2);
    CHECK(PathListHas(sources, Span<const Guid>(once, 3)));
    CHECK(PathListHas(sources, Span<const Guid>(twice, 4)));

    Array<Array<Guid>> none(scene.allocator);
    const Guid other[] = {PathOldDeep};
    REQUIRE(VisitPrefabAliasSources(root, Span<const Guid>(other, 1), &CollectPathSource, &none));
    CHECK(none.IsEmpty());
}

// 표 검증(16.33.12·16.33.13절): 짧은 from·빈 Guid·빈 to·정렬·같은 from·variant는 CorruptData·
// CorruptPackage다. 중첩 배치가 아닌 to는 형식 위반이 아니다(사슬이 끊겼으면 원형이 버린다).
TEST(PrefabPathAlias_MalformedTablesRejected) {
    PathAliasScene alias(205);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    auto rejected = [&](Span<const PrefabPathAlias> aliases) noexcept {
        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        auto made = alias.Resolve(aliases, out, failure);
        CHECK(!made);
        if (made) {
            return;
        }

        CHECK(made.Error() == ErrorCode::CorruptData);
        CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
        CHECK(failure.asset == OuterAsset);
    };
    const Guid one[] = {PathOldNested};
    const Guid two[] = {PathOldNested, PathOldLayer};
    const Guid other[] = {PathOldNested, PathOldDeep};
    const Guid empty[] = {PathOldNested, Guid{}};
    {
        const PrefabPathAlias list[] = {PathAliasOf(scene.allocator, one, NestedSecond)};
        rejected(Span<const PrefabPathAlias>(list, 1));
    }

    {
        const PrefabPathAlias list[] = {PathAliasOf(scene.allocator, empty, NestedSecond)};
        rejected(Span<const PrefabPathAlias>(list, 1));
    }

    {
        const PrefabPathAlias list[] = {PathAliasOf(scene.allocator, two, Guid{})};
        rejected(Span<const PrefabPathAlias>(list, 1));
    }

    {
        const PrefabPathAlias list[] = {PathAliasOf(scene.allocator, two, VanishedNode)};
        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        REQUIRE(alias.Resolve(Span<const PrefabPathAlias>(list, 1), out, failure));
        CHECK(out.root->PathAliases().IsEmpty());
    }

    {
        PrefabPathAlias list[] = {PathAliasOf(scene.allocator, two, NestedSecond),
                                  PathAliasOf(scene.allocator, other, NestedSecond)};
        algo::Sort(Span<PrefabPathAlias>(list, 2), &PrefabPathAliasLess);
        PrefabPathAlias reversed[] = {
            PathAliasOf(scene.allocator, list[1].from.View(), list[1].to),
            PathAliasOf(scene.allocator, list[0].from.View(), list[0].to)};
        rejected(Span<const PrefabPathAlias>(reversed, 2));
        PrefabPathAlias repeated[] = {PathAliasOf(scene.allocator, two, NestedSecond),
                                      PathAliasOf(scene.allocator, two, NestedFirst)};
        rejected(Span<const PrefabPathAlias>(repeated, 2));
    }

    {
        const Array<Guid> tooDeep = PathTooDeep(scene.allocator);
        const PrefabPathAlias list[] = {PathAliasOf(scene.allocator, tooDeep.View(), NestedSecond)};
        rejected(Span<const PrefabPathAlias>(list, 1));
    }

    // variant(기준 있는 입력)는 접두 별칭을 갖지 않는다.
    {
        auto variant = scene.Composite(AssetA, 7);
        variant->base = OuterAsset;
        REQUIRE(variant->pathAliases.TryPushBack(PathAliasOf(scene.allocator, two, NestedSecond)));
        InputBuilder builder(scene, AssetA);
        builder.Add(Move(variant));
        builder.Add(alias.Outer({}));
        builder.Add(alias.Inner());
        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        auto made = Resolve(scene, builder, out, failure);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::CorruptData);
        CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
    }
}

// 내용 해시(16.33.12절): 접두 별칭이 없으면 칸이 없어 해시가 그대로이고, 더하면 바뀌며 값마다
// 다르다.
TEST(PrefabPathAlias_ContentRevisionCoversAliases) {
    ExpandScene scene(206);
    REQUIRE(scene.Ready());
    const uint8 body[] = {1, 2, 3};
    PrefabNodeInfo info;
    info.node = PathOldNode;
    const Span<const uint8> bodyView(body, 3);
    const Span<const PrefabNodeInfo> nodeView(&info, 1);
    const ContentHash plain = ComputePrefabContentRevision(bodyView, nodeView);
    auto none =
        ComputePrefabContentRevision(scene.names, bodyView, nodeView, PrefabCompositionView{});
    REQUIRE(none);
    CHECK(none.Value() == plain);

    const Guid from[] = {PathOldNested, PathOldLayer};
    const PrefabPathAlias one[] = {PathAliasOf(scene.allocator, from, NestedSecond)};
    PrefabCompositionView aliased;
    aliased.pathAliases = Span<const PrefabPathAlias>(one, 1);
    auto withAlias = ComputePrefabContentRevision(scene.names, bodyView, nodeView, aliased);
    REQUIRE(withAlias);
    CHECK(!(withAlias.Value() == plain));

    const PrefabPathAlias changed[] = {PathAliasOf(scene.allocator, from, NestedFirst)};
    aliased.pathAliases = Span<const PrefabPathAlias>(changed, 1);
    auto otherAlias = ComputePrefabContentRevision(scene.names, bodyView, nodeView, aliased);
    REQUIRE(otherAlias);
    CHECK(!(otherAlias.Value() == withAlias.Value()));
}

// spawn 적용(16.33.12절): 레벨 배치 집합의 옛 주소 값 ([N, M], keep).score와 삭제
// ([N, D], keep)가 접두 별칭 대상 노드에 적용된다(진단·unapplied 없음).
TEST(PrefabPathAlias_SpawnAppliesOldAddresses) {
    PathAliasScene alias(207);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const ObjectHandle donor = scene.Scored(TopScore);
    auto donorRecord = scene.Record(donor);
    REQUIRE(donorRecord);
    const Guid toSecond[] = {PathOldNested, PathOldLayer};
    const Guid toFirst[] = {PathOldNested, PathOldDeep};
    PrefabPathAlias aliases[] = {PathAliasOf(scene.allocator, toSecond, NestedSecond),
                                 PathAliasOf(scene.allocator, toFirst, NestedFirst)};
    algo::Sort(Span<PrefabPathAlias>(aliases, 2), &PrefabPathAliasLess);
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(alias.Resolve(Span<const PrefabPathAlias>(aliases, 2), out, failure));
    const SharedPtr<const PrefabArchetype> archetype = out.root;
    const Guid keep = scene.NodeOf(alias.keep);

    SetBuilder set(scene.allocator);
    const uint32 valued = set.ArchetypeAt(toSecond, keep);
    const uint32 removed = set.ArchetypeAt(toFirst, keep);
    REQUIRE(set.set.removed.TryPushBack(removed));
    set.ValueFrom(donorRecord.Value().View(), valued, FieldOf<SaveActor>("score"));
    set.Version(VersionOf<SaveActor>());
    set.Sort();

    Array<PrefabOverrideIssue> issues(scene.allocator);
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(archetype->NodeCount()));
    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.overrides = &set.set;
    params.issues = &issues;
    params.tracked = true;
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params, nodes.View());
    REQUIRE(spawned);
    CHECK(issues.IsEmpty());
    const Guid second[] = {NestedSecond};
    const Guid first[] = {NestedFirst};
    auto secondKeep = archetype->FindNode(Span<const Guid>(second, 1), keep);
    auto firstKeep = archetype->FindNode(Span<const Guid>(first, 1), keep);
    REQUIRE(secondKeep);
    REQUIRE(firstKeep);
    CHECK(scene.ScoreOf(nodes[secondKeep.Value()]) == TopScore);
    CHECK(nodes[firstKeep.Value()].IsNull());
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(spawned.Value().instance);
    REQUIRE(record != nullptr);
    CHECK(record->unapplied.IsEmpty());
}

// 사슬 남기기(16.33.13절): M'을 뒤에 완전히 풀어 중첩이 없는 본문 prefab이어도 [N, M] → [M']는
// 노드 별칭 ([M'], 옛 노드) → keep으로 이어져 남고, [P, Q] → [N]은 남긴 별칭 from 머리 N으로
// 이어져 남는다. 어디로도 이어지지 않는 별칭은 버린다.
TEST(PrefabPathAlias_KeepsLinkedChains) {
    PathAliasScene alias(208);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const Guid keep = scene.NodeOf(alias.keep);
    auto inner = alias.Inner();
    PrefabNodeAlias nodeAlias(scene.allocator);
    REQUIRE(nodeAlias.from.instancePath.TryPushBack(PathUnpackedLayer));
    nodeAlias.from.node = PathOldNode;
    nodeAlias.to = keep;
    REQUIRE(inner->aliases.TryPushBack(Move(nodeAlias)));
    const Guid unpacked[] = {PathOldNested, PathOldLayer};
    const Guid chained[] = {PathOuterOld, PathOuterLayer};
    const Guid loose[] = {PathLoose, PathOldDeep};
    PrefabPathAlias aliases[] = {PathAliasOf(scene.allocator, unpacked, PathUnpackedLayer),
                                 PathAliasOf(scene.allocator, chained, PathOldNested),
                                 PathAliasOf(scene.allocator, loose, NestedSecond)};
    algo::Sort(Span<PrefabPathAlias>(aliases, 3), &PrefabPathAliasLess);
    for (const PrefabPathAlias& entry : aliases) {
        REQUIRE(inner->pathAliases.TryPushBack(
            PathAliasOf(scene.allocator, entry.from.View(), entry.to)));
    }

    InputBuilder builder(scene, InnerAsset);
    builder.Add(Move(inner));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const PrefabArchetype& root = *out.root;
    CHECK(root.PathAliases().Size() == 2);
    auto target = root.FindNode(keep);
    REQUIRE(target);
    auto viaOne = root.FindNode(Span<const Guid>(unpacked, 2), PathOldNode);
    REQUIRE(viaOne);
    CHECK(viaOne.Value() == target.Value());
    const Guid twice[] = {PathOuterOld, PathOuterLayer, PathOldLayer};
    auto viaTwo = root.FindNode(Span<const Guid>(twice, 3), PathOldNode);
    REQUIRE(viaTwo);
    CHECK(viaTwo.Value() == target.Value());
    CHECK(root.FindNode(Span<const Guid>(loose, 2), keep).Error() == ErrorCode::NotFound);

    // 넓히기: 노드 별칭 from 경로 [M']로 풀리는 옛 경로는 [N, M]과 [P, Q, M]이다.
    const Guid head[] = {PathUnpackedLayer};
    Array<Array<Guid>> sources(scene.allocator);
    REQUIRE(VisitPrefabAliasSources(root, Span<const Guid>(head, 1), &CollectPathSource, &sources));
    CHECK(sources.Size() == 2);
    CHECK(PathListHas(sources, Span<const Guid>(unpacked, 2)));
    CHECK(PathListHas(sources, Span<const Guid>(twice, 3)));
}

// 가장 긴 from(16.33.12절 해석): [N, M] → [NestedFirst]와 [N, M, D] → [NestedSecond]가 함께
// 있으면 [N, M, D]는 긴 쪽으로, [N, M]은 짧은 쪽으로 간다.
TEST(PrefabPathAlias_LongestSourceFirst) {
    PathAliasScene alias(209);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const Guid shortFrom[] = {PathOldNested, PathOldLayer};
    const Guid longFrom[] = {PathOldNested, PathOldLayer, PathOldDeep};
    PrefabPathAlias aliases[] = {PathAliasOf(scene.allocator, shortFrom, NestedFirst),
                                 PathAliasOf(scene.allocator, longFrom, NestedSecond)};
    algo::Sort(Span<PrefabPathAlias>(aliases, 2), &PrefabPathAliasLess);
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(alias.Resolve(Span<const PrefabPathAlias>(aliases, 2), out, failure));
    const PrefabArchetype& root = *out.root;
    const Guid keep = scene.NodeOf(alias.keep);
    const Guid first[] = {NestedFirst};
    const Guid second[] = {NestedSecond};
    auto firstKeep = root.FindNode(Span<const Guid>(first, 1), keep);
    auto secondKeep = root.FindNode(Span<const Guid>(second, 1), keep);
    REQUIRE(firstKeep);
    REQUIRE(secondKeep);
    auto viaShort = root.FindNode(Span<const Guid>(shortFrom, 2), keep);
    auto viaLong = root.FindNode(Span<const Guid>(longFrom, 3), keep);
    REQUIRE(viaShort);
    REQUIRE(viaLong);
    CHECK(viaShort.Value() == firstKeep.Value());
    CHECK(viaLong.Value() == secondKeep.Value());
}

// 같은 from에 다른 to(16.33.13절 원형 마무리): Mid가 Outer를 PathMidNested로 두고 Outer 별칭을
// 올린 from과 같은 from의 자기 별칭을 다른 대상으로 가지면
// InvalidArgument·PrefabDuplicateNodeGuid다.
TEST(PrefabPathAlias_SameSourceTwoTargetsRejected) {
    PathAliasScene alias(210);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const Guid from[] = {PathOldNested, PathOldLayer};
    const PrefabPathAlias aliases[] = {PathAliasOf(scene.allocator, from, NestedSecond)};
    auto mid = scene.Composite(MidAsset, 6);
    REQUIRE(mid->nested.TryPushBack(scene.Nested(PathMidNested, OuterAsset)));
    const Guid raised[] = {PathMidNested, PathOldNested, PathOldLayer};
    REQUIRE(mid->pathAliases.TryPushBack(PathAliasOf(scene.allocator, raised, PathMidNested)));
    InputBuilder builder(scene, MidAsset);
    builder.Add(Move(mid));
    builder.Add(alias.Outer(Span<const PrefabPathAlias>(aliases, 1)));
    builder.Add(alias.Inner());
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    auto made = Resolve(scene, builder, out, failure);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
}

// 정규화(16.33.13절 — 노드 별칭 없이 접두 별칭만 있는 원형도 정규화한다): 옛 주소 ([N, M], keep)는
// ([NestedSecond], keep)가 되고, 두 주소가 한 노드로 풀리면
// InvalidArgument·PrefabAliasCollision이다.
TEST(PrefabPathAlias_CanonicalizeAndCollision) {
    PathAliasScene alias(211);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const ObjectHandle donor = scene.Scored(TopScore);
    auto donorRecord = scene.Record(donor);
    REQUIRE(donorRecord);
    const Guid from[] = {PathOldNested, PathOldLayer};
    const PrefabPathAlias aliases[] = {PathAliasOf(scene.allocator, from, NestedSecond)};
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(alias.Resolve(Span<const PrefabPathAlias>(aliases, 1), out, failure));
    const PrefabArchetype& root = *out.root;
    REQUIRE(root.Aliases().IsEmpty());
    REQUIRE(root.HasAddressAliases());
    const Guid keep = scene.NodeOf(alias.keep);
    const Guid second[] = {NestedSecond};

    SetBuilder set(scene.allocator);
    const uint32 old = set.ArchetypeAt(from, keep);
    set.ValueFrom(donorRecord.Value().View(), old, FieldOf<SaveActor>("score"));
    set.Version(VersionOf<SaveActor>());
    set.Sort();
    PrefabOverrideSet canonical(scene.allocator);
    REQUIRE(CanonicalizePrefabOverrideSet(root, set.set, canonical));
    REQUIRE(canonical.addresses.Size() == 1);
    CHECK(PathSameAddress(canonical.addresses[0], Span<const Guid>(second, 1), keep));

    SetBuilder clash(scene.allocator);
    clash.ArchetypeAt(Span<const Guid>(second, 1), keep);
    clash.ArchetypeAt(from, keep);
    PrefabOverrideSet refused(scene.allocator);
    AssetDiagnostic collision;
    auto collided = CanonicalizePrefabOverrideSet(root, clash.set, refused, &collision);
    REQUIRE(!collided);
    CHECK(collided.Error() == ErrorCode::InvalidArgument);
    CHECK(collision.code == AssetDiagnosticCode::PrefabAliasCollision);
}

// spawn 충돌(16.33.13절): 정규 주소와 옛 주소에 값이 함께 있으면 한 값만 적용하고 다른 값은
// PrefabAliasCollision 진단과 unapplied에 남는다(조용히 나중 값이 이기지 않는다).
TEST(PrefabPathAlias_SpawnCollisionUnapplied) {
    PathAliasScene alias(212);
    REQUIRE(alias.Ready());
    ExpandScene& scene = alias.scene;
    const ObjectHandle middleDonor = scene.Scored(MiddleScore);
    const ObjectHandle topDonor = scene.Scored(TopScore);
    auto middleRecord = scene.Record(middleDonor);
    auto topRecord = scene.Record(topDonor);
    REQUIRE(middleRecord);
    REQUIRE(topRecord);
    const Guid from[] = {PathOldNested, PathOldLayer};
    const PrefabPathAlias aliases[] = {PathAliasOf(scene.allocator, from, NestedSecond)};
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(alias.Resolve(Span<const PrefabPathAlias>(aliases, 1), out, failure));
    const SharedPtr<const PrefabArchetype> archetype = out.root;
    const Guid keep = scene.NodeOf(alias.keep);
    const Guid second[] = {NestedSecond};

    SetBuilder set(scene.allocator);
    const uint32 canonical = set.ArchetypeAt(Span<const Guid>(second, 1), keep);
    const uint32 old = set.ArchetypeAt(from, keep);
    set.ValueFrom(middleRecord.Value().View(), canonical, FieldOf<SaveActor>("score"));
    set.ValueFrom(topRecord.Value().View(), old, FieldOf<SaveActor>("score"));
    set.Version(VersionOf<SaveActor>());
    set.Sort();

    Array<PrefabOverrideIssue> issues(scene.allocator);
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(archetype->NodeCount()));
    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.overrides = &set.set;
    params.issues = &issues;
    params.tracked = true;
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params, nodes.View());
    REQUIRE(spawned);
    CHECK(PathIssueCount(issues.View(), AssetDiagnosticCode::PrefabAliasCollision,
                         PrefabOverrideEntryKind::Value) == 1);
    auto target = archetype->FindNode(Span<const Guid>(second, 1), keep);
    REQUIRE(target);
    const int32 score = scene.ScoreOf(nodes[target.Value()]);
    CHECK((score == MiddleScore || score == TopScore));
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(spawned.Value().instance);
    REQUIRE(record != nullptr);
    CHECK(record->unapplied.Size() == 1);
}

} // namespace prefab_path_alias_tests_file
