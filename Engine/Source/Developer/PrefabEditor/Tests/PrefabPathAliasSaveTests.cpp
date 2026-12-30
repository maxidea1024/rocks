#include <Prefab/PrefabAlias.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include "PrefabUnpackOneLevelTestScene.h"

// 접두 별칭 저장·세션 시험이다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.12·16.33.13절
// PF7e3c1): 저장은 사슬이 이어지지 않는 별칭(to가 중첩 배치도, 남는 별칭 from 머리도 아님)과 from
// 머리가 다시 놓인 중첩인 별칭을 버리고 정렬·중복을 줄이며, 형식 위반·같은 from에 다른 to를
// 거부한다. 세션 열기는 저장물 접두 별칭을 복사하고 SaveInput으로 넘긴다. 명시 표지는 옛 경로
// 열쇠에서 정규 주소로 옮기되 정방향 해석이 다른 노드로 가는 옛 주소는 옮기지 않는다.
namespace rocks::prefab_placement_test::path_alias_save_file {

using namespace layered_test;
using namespace one_level_test;

namespace {

// 옛 경로 원소다(한 층 풀기 전 중첩 N과 그 직속 층 M·X).
constexpr Guid PathSaveOldNested{0x50534f4eull, 1};
constexpr Guid PathSaveOldLayer{0x50534f4cull, 2};
constexpr Guid PathSaveOldOther{0x50534f58ull, 3};
// 이 prefab 중첩 배치가 아닌 to다(저장이 버린다).
constexpr Guid PathSaveMissing{0x50534d49ull, 4};
// 사슬 앞 고리의 옛 경로 원소다([P, Q] → N — N은 남는 별칭 from 머리).
constexpr Guid PathSaveChainOld{0x50534350ull, 5};
constexpr Guid PathSaveChainLayer{0x50534351ull, 6};
// 다시 놓인 중첩 아래 옛 원소다(from 머리가 중첩 배치 — 저장이 버린다).
constexpr Guid PathSaveUnder{0x50535544ull, 7};

PrefabPathAlias PathSaveAlias(Allocator& allocator, Span<const Guid> from, Guid to) noexcept {
    PrefabPathAlias alias(allocator);
    CHECK(alias.from.TryAppend(from));
    alias.to = to;
    return alias;
}

// Leaf를 OneLevelNested로 둔 Outer를 aliases와 함께 저장한다(중첩 인스턴스는 지운다).
Result<void> PathSaveOuter(SaveScene& save, Span<const PrefabPathAlias> aliases) noexcept {
    auto nested = save.Place(OneLevelNested, OneLevelLeafId, At(FirstX, 0.0, 0.0));
    if (!nested) {
        return Result<void>::Failure(nested.Error());
    }

    const PrefabInstanceId ids[] = {nested.Value()};
    PrefabSaveInput input = save.Input(ids);
    input.pathAliases = aliases;
    auto saved = save.Save(input, OuterId);
    if (!OneLevelDestroyInstance(save, nested.Value())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
}

} // namespace

// 저장(16.33.12·16.33.13절): 사슬이 이어지지 않는 별칭과 from 머리가 지금 중첩 배치인 별칭(Warning
// 로그)은 버리고, 남긴 별칭 from 머리로 이어지는 [P, Q] → [N]은 남기며, 같은 별칭 둘은 하나로
// 줄인다. 펼친 원형은 옛 주소 ([N, M], leafA)와 ([P, Q, M], leafA)를 ([OneLevelNested], leafA)로
// 찾는다. 세션 열기는 접두 별칭을 복사하고 다시 저장해도 그대로다.
TEST(PrefabPathAlias_SaveKeepsLinkedChains) {
    SaveScene save("prefab-path-alias-save");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    Allocator& allocator = save.scene.env.allocator;
    const Guid kept[] = {PathSaveOldNested, PathSaveOldLayer};
    const Guid dropped[] = {PathSaveOldNested, PathSaveOldOther};
    const Guid chained[] = {PathSaveChainOld, PathSaveChainLayer};
    const Guid under[] = {OneLevelNested, PathSaveUnder};
    const PrefabPathAlias aliases[] = {PathSaveAlias(allocator, kept, OneLevelNested),
                                       PathSaveAlias(allocator, dropped, PathSaveMissing),
                                       PathSaveAlias(allocator, kept, OneLevelNested),
                                       PathSaveAlias(allocator, chained, PathSaveOldNested),
                                       PathSaveAlias(allocator, under, OneLevelNested)};
    {
        LogCount placedAgain("which is placed again");
        REQUIRE(PathSaveOuter(save, Span<const PrefabPathAlias>(aliases, 5)));
        CHECK(placedAgain.Count() == 1);
    }

    PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->pathAliases.Size() == 2);
    const PrefabPathAlias* keptAlias = nullptr;
    const PrefabPathAlias* chainAlias = nullptr;
    for (const PrefabPathAlias& alias : asset->pathAliases) {
        if (SamePrefabInstancePath(alias.from.View(), Span<const Guid>(kept, 2))) {
            keptAlias = &alias;
        } else if (SamePrefabInstancePath(alias.from.View(), Span<const Guid>(chained, 2))) {
            chainAlias = &alias;
        }
    }

    REQUIRE(keptAlias != nullptr);
    REQUIRE(chainAlias != nullptr);
    CHECK(keptAlias->to == OneLevelNested);
    CHECK(chainAlias->to == PathSaveOldNested);

    auto source = save.Archetype(OuterId);
    REQUIRE(source);
    const PrefabArchetype& archetype = *source.Value().archetype;
    const Guid layer[] = {OneLevelNested};
    auto target = archetype.FindNode(Span<const Guid>(layer, 1), nodes.leafA);
    auto viaAlias = archetype.FindNode(Span<const Guid>(kept, 2), nodes.leafA);
    REQUIRE(target);
    REQUIRE(viaAlias);
    CHECK(viaAlias.Value() == target.Value());
    const Guid twice[] = {PathSaveChainOld, PathSaveChainLayer, PathSaveOldLayer};
    auto viaChain = archetype.FindNode(Span<const Guid>(twice, 3), nodes.leafA);
    REQUIRE(viaChain);
    CHECK(viaChain.Value() == target.Value());
    CHECK(archetype.FindNode(Span<const Guid>(dropped, 2), nodes.leafA).Error() ==
          ErrorCode::NotFound);

    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession session(allocator);
    REQUIRE(open.Open(session));
    REQUIRE(session.PathAliases().Size() == 2);
    CHECK(session.SaveInput(*open.side.prefabs).pathAliases.Size() == 2);
    const ContentHash before = asset->contentRevision;
    REQUIRE(open.Resave(session));
    asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->pathAliases.Size() == 2);
    CHECK(asset->contentRevision == before);
}

// 저장 거부(16.33.12절): 짧은 from·빈 Guid·빈 to·같은 from에 다른 to는 InvalidArgument이고 저장물은
// 그대로다.
TEST(PrefabPathAlias_SaveRejectsMalformed) {
    SaveScene save("prefab-path-alias-save-reject");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    Allocator& allocator = save.scene.env.allocator;
    const Guid one[] = {PathSaveOldNested};
    const Guid two[] = {PathSaveOldNested, PathSaveOldLayer};
    const Guid empty[] = {PathSaveOldNested, Guid{}};
    auto refused = [&](Span<const PrefabPathAlias> aliases) noexcept {
        LogCount invalid("save got invalid path aliases");
        auto saved = PathSaveOuter(save, aliases);
        CHECK(!saved);
        CHECK(OneLevelErrorOf(saved) == ErrorCode::InvalidArgument);
        CHECK(invalid.Count() == 1);
    };
    {
        const PrefabPathAlias list[] = {PathSaveAlias(allocator, one, OneLevelNested)};
        refused(Span<const PrefabPathAlias>(list, 1));
    }

    {
        const PrefabPathAlias list[] = {PathSaveAlias(allocator, empty, OneLevelNested)};
        refused(Span<const PrefabPathAlias>(list, 1));
    }

    {
        const PrefabPathAlias list[] = {PathSaveAlias(allocator, two, Guid{})};
        refused(Span<const PrefabPathAlias>(list, 1));
    }

    {
        auto second = save.Place(OneLevelSecondNested, OneLevelLeafId, At(0.0, FirstX, 0.0));
        REQUIRE(second);
        auto first = save.Place(OneLevelNested, OneLevelLeafId, At(FirstX, 0.0, 0.0));
        REQUIRE(first);
        const PrefabPathAlias list[] = {PathSaveAlias(allocator, two, OneLevelNested),
                                        PathSaveAlias(allocator, two, OneLevelSecondNested)};
        const PrefabInstanceId ids[] = {first.Value(), second.Value()};
        PrefabSaveInput input = save.Input(ids);
        input.pathAliases = Span<const PrefabPathAlias>(list, 2);
        LogCount invalid("one path alias source has two targets");
        auto saved = save.Save(input, OuterId);
        CHECK(!saved);
        CHECK(invalid.Count() == 1);
        REQUIRE(OneLevelDestroyInstance(save, first.Value()));
        REQUIRE(OneLevelDestroyInstance(save, second.Value()));
    }

    PrefabAsset* asset = save.Asset(OuterId);
    REQUIRE(asset != nullptr);
    CHECK(asset->pathAliases.IsEmpty());
}

// 명시 표지(16.33.12절): 옛 경로 열쇠 ([N, M], leafA)의 표지가 정규 주소 ([OneLevelNested],
// leafA)로 옮겨진다. 별칭이 가리키지 않는 옛 경로 표지는 그대로다.
TEST(PrefabPathAlias_ApplyAliasesMovesMarks) {
    SaveScene save("prefab-path-alias-marks");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    Allocator& allocator = save.scene.env.allocator;
    const Guid kept[] = {PathSaveOldNested, PathSaveOldLayer};
    const Guid other[] = {PathSaveOldNested, PathSaveOldOther};
    const PrefabPathAlias aliases[] = {PathSaveAlias(allocator, kept, OneLevelNested)};
    REQUIRE(PathSaveOuter(save, Span<const PrefabPathAlias>(aliases, 1)));
    auto source = save.Archetype(OuterId);
    REQUIRE(source);
    const PrefabArchetype& archetype = *source.Value().archetype;
    auto lease = save.scene.env.types.Acquire(GeneratedType<SaveActor>::Id());
    REQUIRE(lease);
    const PathStep scoreSteps[] = {{FieldOf<SaveActor>("score")}};
    const Guid layer[] = {OneLevelNested};
    const PrefabNodeRef oldRef(Span<const Guid>(kept, 2), nodes.leafA);
    const PrefabNodeRef otherRef(Span<const Guid>(other, 2), nodes.leafA);
    const PrefabNodeRef newRef(Span<const Guid>(layer, 1), nodes.leafA);

    PrefabExplicitOverrides marks(allocator);
    REQUIRE(marks.Add(oldRef, lease.Value(), scoreSteps));
    REQUIRE(marks.Add(otherRef, lease.Value(), scoreSteps));
    REQUIRE(marks.ApplyAliases(archetype));
    CHECK(marks.Units(oldRef) == nullptr);
    const OverrideSet* moved = marks.Units(newRef);
    REQUIRE(moved != nullptr);
    CHECK(moved->Contains(Span<const PathStep>(scoreSteps)));
    CHECK(marks.Units(otherRef) != nullptr);
    // 두 번 불러도 같다.
    REQUIRE(marks.ApplyAliases(archetype));
    CHECK(marks.Units(newRef) != nullptr);
}

// 정방향 확인(16.33.13절 명시 표지): Outer가 Mid(⊃ Leaf OneLevelNested)를 OneLevelMiddle로, Leaf를
// OneLevelSecondNested로 두고 [N, M] → [OneLevelMiddle], [N, M, OneLevelNested] →
// [OneLevelSecondNested]를 가지면, 행 [OneLevelMiddle, OneLevelNested]를 거꾸로 넓힌 옛 경로
// [N, M, OneLevelNested]는 정방향으로는 더 긴 별칭이 먼저 맞아 둘째 Leaf로 간다. 그 표지는 둘째
// Leaf 노드로만 옮긴다.
TEST(PrefabPathAlias_ApplyAliasesFollowsForward) {
    SaveScene save("prefab-path-alias-forward");
    REQUIRE(save.ready);
    OneLevelOuter nodes;
    REQUIRE(OneLevelAuthorLeaf(save, nodes));
    World& world = *save.side.world;
    Allocator& allocator = save.scene.env.allocator;
    REQUIRE(save.NewPrefab(OneLevelMidId, OneLevelMidPath));
    auto leaf = save.Place(OneLevelNested, OneLevelLeafId, At(FirstX, 0.0, 0.0));
    REQUIRE(leaf);
    const PrefabInstanceId midIds[] = {leaf.Value()};
    REQUIRE(save.Save(save.Input(midIds), OneLevelMidId));
    REQUIRE(OneLevelDestroyInstance(save, leaf.Value()));
    auto mid = save.Place(OneLevelMiddle, OneLevelMidId, At(0.0, FirstX, 0.0));
    auto second = save.Place(OneLevelSecondNested, OneLevelLeafId, At(0.0, 0.0, FirstX));
    REQUIRE(mid);
    REQUIRE(second);
    const Guid shortFrom[] = {PathSaveOldNested, PathSaveOldLayer};
    const Guid longFrom[] = {PathSaveOldNested, PathSaveOldLayer, OneLevelNested};
    const PrefabPathAlias aliases[] = {PathSaveAlias(allocator, shortFrom, OneLevelMiddle),
                                       PathSaveAlias(allocator, longFrom, OneLevelSecondNested)};
    const PrefabInstanceId outerIds[] = {mid.Value(), second.Value()};
    PrefabSaveInput input = save.Input(outerIds);
    input.pathAliases = Span<const PrefabPathAlias>(aliases, 2);
    REQUIRE(save.Save(input, OuterId));
    REQUIRE(OneLevelDestroyInstance(save, mid.Value()));
    REQUIRE(OneLevelDestroyInstance(save, second.Value()));
    REQUIRE(world.Settle());

    auto source = save.Archetype(OuterId);
    REQUIRE(source);
    const PrefabArchetype& archetype = *source.Value().archetype;
    const Guid midLeaf[] = {OneLevelMiddle, OneLevelNested};
    const Guid secondLeaf[] = {OneLevelSecondNested};
    auto midNode = archetype.FindNode(Span<const Guid>(midLeaf, 2), nodes.leafA);
    auto secondNode = archetype.FindNode(Span<const Guid>(secondLeaf, 1), nodes.leafA);
    auto forward = archetype.FindNode(Span<const Guid>(longFrom, 3), nodes.leafA);
    REQUIRE(midNode);
    REQUIRE(secondNode);
    REQUIRE(forward);
    CHECK(forward.Value() == secondNode.Value());

    auto lease = save.scene.env.types.Acquire(GeneratedType<SaveActor>::Id());
    REQUIRE(lease);
    const PathStep scoreSteps[] = {{FieldOf<SaveActor>("score")}};
    const PrefabNodeRef oldRef(Span<const Guid>(longFrom, 3), nodes.leafA);
    const PrefabNodeRef midRef(Span<const Guid>(midLeaf, 2), nodes.leafA);
    const PrefabNodeRef secondRef(Span<const Guid>(secondLeaf, 1), nodes.leafA);
    PrefabExplicitOverrides marks(allocator);
    REQUIRE(marks.Add(oldRef, lease.Value(), scoreSteps));
    REQUIRE(marks.ApplyAliases(archetype));
    CHECK(marks.Units(oldRef) == nullptr);
    CHECK(marks.Units(midRef) == nullptr);
    CHECK(marks.Units(secondRef) != nullptr);
}

} // namespace rocks::prefab_placement_test::path_alias_save_file
