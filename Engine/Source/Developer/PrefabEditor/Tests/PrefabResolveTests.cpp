#include "PrefabResolveTestScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>

// 기준·중첩 걷기 시험이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.13절 PF6b): 해석 키의
// 기준·중첩 반영, 순환·깊이·노드 한도의 점진 판정(처음 만남·완료 표·키 메모 경로), 없음·손상
// 진단, 키 메모의 구성·저장·Forget 무효화, 입력 모으기(대각선 공유 한 번·캐시 적중·기억한 실패).
using namespace rocks;

namespace prefab_resolve_tests_file {

using namespace rocks::prefab_resolve_test_support;

// 해석 키는 기준·중첩의 키를 담는다: 잎을 다시 저장하면 variant·중첩 holder 키가 바뀌고(키 메모가
// 있어도 — contentRevision 대조), 기준을 바꾸거나 중첩을 더해도 바뀐다. 잎 항목 키는 직접 키와
// 같고, 같은 내용이면 새 캐시로 걸어도 같은 키다.
TEST(PrefabRevision_ResolvedChangesWithBaseAndNested) {
    ResolveScene scene("prefab-resolve-key");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Leaf(LeafSecond, SecondScore));
    REQUIRE(scene.Empty(Variant));
    REQUIRE(scene.MakeVariant(Variant, LeafFirst));
    REQUIRE(scene.Empty(Holder));
    REQUIRE(scene.AddNested(Holder, LeafFirst, FirstInstance));

    PrefabArchetypeCache cache(scene.env.allocator);
    PrefabResolveInput input(scene.env.allocator);
    REQUIRE(scene.Collect(cache, Variant, input));
    REQUIRE(input.entries.Size() == 2);
    CHECK(input.entries[0].asset == FixedId(Variant));
    CHECK(input.root == FixedId(Variant));
    CHECK(input.rootKey == input.entries[0].key);
    const PrefabResolveEntry* leaf = EntryOf(input, LeafFirst);
    REQUIRE(leaf != nullptr);
    CHECK(leaf->key == scene.LeafKey(LeafFirst));
    CHECK(!(input.rootKey == leaf->key));
    const ContentHash variantFirst = input.rootKey;
    const ContentHash holderFirst = scene.RootKey(cache, Holder);
    CHECK(!(holderFirst == variantFirst));
    CHECK(cache.FindKeyMemo(FixedId(Variant), ClassDefaultsConfiguration::Editor) != nullptr);

    // 같은 내용 — 새 캐시도 같은 키다.
    {
        PrefabArchetypeCache fresh(scene.env.allocator);
        CHECK(scene.RootKey(fresh, Variant) == variantFirst);
        CHECK(scene.RootKey(fresh, Holder) == holderFirst);
    }

    // 잎 다시 저장(Forget 없음) — 메모 대조가 알아챈다.
    REQUIRE(scene.Resave(LeafFirst, ChangedScore));
    const ContentHash variantSecond = scene.RootKey(cache, Variant);
    const ContentHash holderSecond = scene.RootKey(cache, Holder);
    CHECK(!(variantSecond == variantFirst));
    CHECK(!(holderSecond == holderFirst));
    {
        PrefabArchetypeCache fresh(scene.env.allocator);
        CHECK(scene.RootKey(fresh, Variant) == variantSecond);
        CHECK(scene.RootKey(fresh, Holder) == holderSecond);
    }

    // 기준 바꾸기·중첩 더하기.
    REQUIRE(scene.MakeVariant(Variant, LeafSecond));
    CHECK(!(scene.RootKey(cache, Variant) == variantSecond));
    REQUIRE(scene.AddNested(Holder, LeafSecond, SecondInstance));
    CHECK(!(scene.RootKey(cache, Holder) == holderSecond));
}

// 순환은 CorruptData·PrefabCycle이다(asset은 다시 가리킨 쪽, related는 스택에 있던 prefab): 중첩
// 둘의 순환, 자기 자신을 기준으로 둔 variant, 중첩 안 추가 중첩(+2 간선)으로 닫힌 순환.
TEST(PrefabChain_CycleRejected) {
    ResolveScene scene("prefab-resolve-cycle");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Empty(CycleA));
    REQUIRE(scene.Empty(CycleB));
    REQUIRE(scene.AddNested(CycleA, CycleB, FirstInstance));
    REQUIRE(scene.AddNested(CycleB, CycleA, FirstInstance));
    REQUIRE(scene.Empty(SelfVariant));
    REQUIRE(scene.MakeVariant(SelfVariant, SelfVariant));
    REQUIRE(scene.Empty(AddedCycle));
    REQUIRE(scene.AddNestedAdded(AddedCycle, LeafFirst, AddedCycle));

    PrefabArchetypeCache cache(scene.env.allocator);
    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    auto cycle = scene.Collect(cache, CycleA, input, &failure);
    REQUIRE(!cycle);
    CHECK(cycle.Error() == ErrorCode::CorruptData);
    CheckFailure(failure, ErrorCode::CorruptData, AssetDiagnosticCode::PrefabCycle, CycleB, CycleA);
    CHECK(input.entries.IsEmpty());

    auto self = scene.Collect(cache, SelfVariant, input, &failure);
    REQUIRE(!self);
    CheckFailure(failure, ErrorCode::CorruptData, AssetDiagnosticCode::PrefabCycle, SelfVariant,
                 SelfVariant);

    auto added = scene.Collect(cache, AddedCycle, input, &failure);
    REQUIRE(!added);
    CheckFailure(failure, ErrorCode::CorruptData, AssetDiagnosticCode::PrefabCycle, AddedCycle,
                 AddedCycle);
    // 실패한 걷기는 메모를 남기지 않는다.
    CHECK(cache.FindKeyMemo(FixedId(CycleA), ClassDefaultsConfiguration::Editor) == nullptr);
}

// 한도는 처음 만남 경로에서 점진적으로 멈춘다: 기준 사슬 16은 통과·17은 PrefabDepthExceeded이고
// 넘는 칸의 잎은 열지 않는다. 중첩 깊이도 같다. 중첩 안 추가 중첩은 깊이 +2다(14단 중첩을 +2로
// 달면 16 통과, 15단이면 17 실패). 층마다 사슬을 새로 센다(중첩 안 16단 variant 사슬 통과).
TEST(PrefabChain_LimitsStopIncrementally) {
    ResolveScene scene("prefab-resolve-limits");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    for (uint32 index = 1; index <= BaseOver; ++index) {
        REQUIRE(scene.Empty(BaseChain + index));
        REQUIRE(
            scene.MakeVariant(BaseChain + index, index == 1 ? LeafFirst : BaseChain + index - 1));
        REQUIRE(scene.Empty(NestChain + index));
        REQUIRE(scene.AddNested(NestChain + index, index == 1 ? LeafFirst : NestChain + index - 1,
                                FirstInstance));
    }

    REQUIRE(scene.Empty(PlusTwoOk));
    REQUIRE(scene.AddNestedAdded(PlusTwoOk, LeafFirst, NestChain + MaxPrefabNestingDepth - 2));
    REQUIRE(scene.Empty(PlusTwoDeep));
    REQUIRE(scene.AddNestedAdded(PlusTwoDeep, LeafFirst, NestChain + MaxPrefabNestingDepth - 1));
    REQUIRE(scene.Empty(Holder));
    REQUIRE(scene.AddNested(Holder, BaseChain + MaxPrefabBaseDepth, FirstInstance));

    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(scene.Collect(cache, BaseChain + MaxPrefabBaseDepth, input, &failure));
        CHECK(input.entries.Size() == MaxPrefabBaseDepth + 1);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        Counting counting(scene.env.allocator, {});
        auto deep = scene.Collect(cache, BaseChain + BaseOver, input, &failure, &counting);
        REQUIRE(!deep);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabDepthExceeded,
                     BaseChain + 1, LeafFirst);
        CHECK(counting.Count(LeafFirst) == 0);
        CHECK(counting.Count(BaseChain + 1) == 1);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(scene.Collect(cache, NestChain + MaxPrefabNestingDepth, input, &failure));
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        Counting counting(scene.env.allocator, {});
        auto deep = scene.Collect(cache, NestChain + NestOver, input, &failure, &counting);
        REQUIRE(!deep);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabDepthExceeded,
                     NestChain + 1, LeafFirst);
        CHECK(counting.Count(LeafFirst) == 0);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(scene.Collect(cache, PlusTwoOk, input, &failure));
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        auto deep = scene.Collect(cache, PlusTwoDeep, input, &failure);
        REQUIRE(!deep);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabDepthExceeded,
                     NestChain + 1, LeafFirst);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(scene.Collect(cache, Holder, input, &failure));
    }
}

// 없음·손상 진단이다: 없는 기준 PrefabMissingBase, 없는 중첩·추가 중첩 PrefabMissingNested(asset은
// 가리킨 prefab, related는 없는 id), prefab이 아닌 대상은 편집기 공급 진단 TypeMismatch, 형식이
// 어긋난 중첩은 ValidatePrefabComposition(Loaded) 진단 그대로(CorruptData·CorruptPackage), 없는
// 뿌리는 공급 오류, 빈 공급·뿌리는 InvalidArgument.
TEST(PrefabChain_MissingBaseAndNested) {
    ResolveScene scene("prefab-resolve-missing");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Empty(MissingBaseHolder));
    REQUIRE(scene.MakeVariant(MissingBaseHolder, Missing));
    REQUIRE(scene.Empty(MissingNestedHolder));
    REQUIRE(scene.AddNested(MissingNestedHolder, Missing, FirstInstance));
    REQUIRE(scene.Empty(MissingAddedHolder));
    REQUIRE(scene.AddNestedAdded(MissingAddedHolder, LeafFirst, Missing));
    REQUIRE(scene.Empty(WrongTypeHolder));
    REQUIRE(scene.AddNested(WrongTypeHolder, BaseId, FirstInstance));
    // 기준과 중첩을 함께 둔 꼴은 형식 위반이다.
    REQUIRE(scene.Empty(BrokenChild));
    REQUIRE(scene.MakeVariant(BrokenChild, LeafFirst));
    REQUIRE(scene.AddNested(BrokenChild, LeafFirst, FirstInstance));
    REQUIRE(scene.Empty(BrokenHolder));
    REQUIRE(scene.AddNested(BrokenHolder, BrokenChild, FirstInstance));

    PrefabArchetypeCache cache(scene.env.allocator);
    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    auto base = scene.Collect(cache, MissingBaseHolder, input, &failure);
    REQUIRE(!base);
    CHECK(failure.error != ErrorCode::None);
    CHECK(failure.code == AssetDiagnosticCode::PrefabMissingBase);
    CHECK(failure.asset == FixedId(MissingBaseHolder));
    CHECK(failure.related == FixedId(Missing));

    auto nested = scene.Collect(cache, MissingNestedHolder, input, &failure);
    REQUIRE(!nested);
    CHECK(failure.code == AssetDiagnosticCode::PrefabMissingNested);
    CHECK(failure.asset == FixedId(MissingNestedHolder));
    CHECK(failure.related == FixedId(Missing));

    // 실패 로그 기록이 남았다. 고쳐서 걷기가 성공하면 뿌리의 기록이 지워진다(다시 깨지면 다시
    // 로그).
    const AssetId nestedRoot = FixedId(MissingNestedHolder);
    CHECK(!cache.NoteFirstFailure(nestedRoot, AssetDiagnosticCode::PrefabMissingNested,
                                  FixedId(Missing)));
    {
        PrefabAsset* holder = scene.Mutable(MissingNestedHolder);
        REQUIRE(holder != nullptr);
        holder->nested[0].prefab.asset = FixedId(LeafFirst);
        scene.Touch(*holder);
    }

    REQUIRE(scene.Collect(cache, MissingNestedHolder, input, &failure));
    CHECK(cache.NoteFirstFailure(nestedRoot, AssetDiagnosticCode::PrefabMissingNested,
                                 FixedId(Missing)));

    auto added = scene.Collect(cache, MissingAddedHolder, input, &failure);
    REQUIRE(!added);
    CHECK(failure.code == AssetDiagnosticCode::PrefabMissingNested);
    CHECK(failure.asset == FixedId(MissingAddedHolder));
    CHECK(failure.related == FixedId(Missing));

    auto wrong = scene.Collect(cache, WrongTypeHolder, input, &failure);
    REQUIRE(!wrong);
    CHECK(wrong.Error() == ErrorCode::TypeMismatch);
    CHECK(failure.code == AssetDiagnosticCode::TypeMismatch);
    CHECK(failure.asset == FixedId(BaseId));

    auto broken = scene.Collect(cache, BrokenHolder, input, &failure);
    REQUIRE(!broken);
    CHECK(broken.Error() == ErrorCode::CorruptData);
    CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
    CHECK(failure.asset == FixedId(BrokenChild));

    auto root = scene.Collect(cache, Missing, input, &failure);
    REQUIRE(!root);
    CHECK(failure.asset == FixedId(Missing));
    CHECK(failure.code != AssetDiagnosticCode::PrefabMissingBase);
    CHECK(failure.code != AssetDiagnosticCode::PrefabMissingNested);

    PrefabResolveSources empty;
    auto none = CollectPrefabResolveInput(empty, cache, scene.env.allocator, scene.env.types,
                                          ClassDefaultsConfiguration::Editor, FixedId(Holder),
                                          input, &failure);
    REQUIRE(!none);
    CHECK(none.Error() == ErrorCode::InvalidArgument);
    auto null = CollectPrefabResolveInput(scene.EditorSources(cache), cache, scene.env.allocator,
                                          scene.env.types, ClassDefaultsConfiguration::Editor,
                                          AssetId{}, input, &failure);
    REQUIRE(!null);
    CHECK(null.Error() == ErrorCode::InvalidArgument);
}

// 대각선 공유와 키 메모 경로도 깊이·노드를 판정한다:
// - 4배 사슬(P_i가 P_{i-1}을 네 번 중첩): 노드 4^i·n이 MaxPrefabInstanceNodes를 넘는 첫 i에서
//   PrefabNodeLimit(두 번째 이후 배치 — 완료 표 경로). 각 prefab은 한 번만 걷는다(머리 1 + 입력
//   1). 배가 사슬은 합 한도(65536)에 닿기 전에 깊이 한도(16)를 넘으므로 4배다.
// - 같은 실패를 키 메모 경로로도 낸다(P_{i-1}을 먼저 걸어 메모를 남긴 캐시).
// - 메모로 건너뛴 16단 중첩을 한 층 더 감싸면 메모 자리에서 PrefabDepthExceeded(related = 16단
// 뿌리).
// - 메모에서 옮긴 의존을 같은 걷기의 더 깊은 자리에서 다시 만나도 판정한다.
TEST(PrefabChain_DiagonalReuseStillChecksDepthAndNodes) {
    ResolveScene scene("prefab-resolve-diagonal");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    const uint32 leafNodes = scene.Mutable(LeafFirst)->objectCount;
    REQUIRE(leafNodes > 0);
    uint32 over = 0;
    uint64 nodes = leafNodes;
    while (nodes <= MaxPrefabInstanceNodes) {
        nodes *= ChainFanOut;
        ++over;
    }

    REQUIRE(over >= 2);
    REQUIRE(over <= MaxDoubling);
    REQUIRE(over < MaxPrefabNestingDepth);
    const Guid instances[ChainFanOut] = {FirstInstance, SecondInstance, ThirdInstance,
                                         FourthInstance};
    for (uint32 index = 1; index <= over; ++index) {
        const uint64 child = index == 1 ? LeafFirst : Doubling + index - 1;
        REQUIRE(scene.Empty(Doubling + index));
        for (const Guid& instance : instances) {
            REQUIRE(scene.AddNested(Doubling + index, child, instance));
        }
    }

    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        Counting counting(scene.env.allocator, {});
        REQUIRE(scene.Collect(cache, Doubling + over - 1, input, &failure, &counting));
        CHECK(input.entries.Size() == over);
        CHECK(counting.Count(LeafFirst) == 2);
        CHECK(counting.Count(Doubling + 1) == 2);
        const PrefabKeyMemo* memo =
            cache.FindKeyMemo(FixedId(Doubling + over - 1), ClassDefaultsConfiguration::Editor);
        REQUIRE(memo != nullptr);
        CHECK(memo->dependencies.Size() == over);

        // 메모 경로: 바깥 한 단은 메모 P_{over-1}을 옮기고 뒤 배치(완료 표)에서 넘는다.
        auto viaMemo = scene.Collect(cache, Doubling + over, input, &failure);
        REQUIRE(!viaMemo);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabNodeLimit,
                     Doubling + over, Doubling + over - 1);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        auto fresh = scene.Collect(cache, Doubling + over, input, &failure);
        REQUIRE(!fresh);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabNodeLimit,
                     Doubling + over, Doubling + over - 1);
    }

    // 깊이: 16단 중첩을 메모로 남긴 뒤 한 층 감싼다.
    for (uint32 index = 1; index <= MaxPrefabNestingDepth; ++index) {
        REQUIRE(scene.Empty(NestChain + index));
        REQUIRE(scene.AddNested(NestChain + index, index == 1 ? LeafFirst : NestChain + index - 1,
                                FirstInstance));
    }

    REQUIRE(scene.Empty(MemoOuter));
    REQUIRE(scene.AddNested(MemoOuter, NestChain + MaxPrefabNestingDepth, FirstInstance));
    // 같은 걷기 재회: MemoShared가 14단을 중첩하고(메모 — MemoRoot 아래 깊이 1 + 1 + 14 = 16 통과),
    // MemoDeep은 잎 배치 안 추가 중첩(+2)으로 14단을 단다. MemoRoot가 둘을 차례로 중첩하면 메모에서
    // 옮긴 14단을 두 번째 자리에서 다시 만나 깊이 1 + 2 + 14 = 17로 넘는다.
    const uint64 shared = NestChain + MaxPrefabNestingDepth - 2;
    REQUIRE(scene.Empty(MemoShared));
    REQUIRE(scene.AddNested(MemoShared, shared, FirstInstance));
    REQUIRE(scene.Empty(MemoDeep));
    REQUIRE(scene.AddNestedAdded(MemoDeep, LeafFirst, shared));
    REQUIRE(scene.Empty(MemoRoot));
    REQUIRE(scene.AddNested(MemoRoot, MemoShared, FirstInstance));
    REQUIRE(scene.AddNested(MemoRoot, MemoDeep, SecondInstance));
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(scene.Collect(cache, NestChain + MaxPrefabNestingDepth, input, &failure));
        auto wrapped = scene.Collect(cache, MemoOuter, input, &failure);
        REQUIRE(!wrapped);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabDepthExceeded,
                     MemoOuter, NestChain + MaxPrefabNestingDepth);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(scene.Collect(cache, MemoShared, input, &failure));
        auto again = scene.Collect(cache, MemoRoot, input, &failure);
        REQUIRE(!again);
        CheckFailure(failure, ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabDepthExceeded,
                     MemoDeep, shared);
        CHECK(cache.FindKeyMemo(FixedId(MemoShared), ClassDefaultsConfiguration::Editor) !=
              nullptr);
    }
}

// 키 메모 무효화다: 기준·중첩 있는 prefab만 메모가 있고 구성이 다르면 쓰지 않는다(Cooked 걷기 키는
// Editor와 다르고, 다시 Editor로 걸면 처음 키). 저장(Forget 없음)은 contentRevision 대조가
// 알아챈다. Forget(의존)은 그 의존을 담은 메모를 지운다. 실패 로그 기록은 (뿌리, 코드, related)마다
// 한 번이고 Forget(뿌리 또는 related)이 지운다.
TEST(PrefabRevision_KeyMemoInvalidatedOnSaveAndDiscard) {
    ResolveScene scene("prefab-resolve-memo");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Empty(Holder));
    REQUIRE(scene.AddNested(Holder, LeafFirst, FirstInstance));

    PrefabArchetypeCache cache(scene.env.allocator);
    const ContentHash editorFirst = scene.RootKey(cache, Holder);
    CHECK(cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Editor) != nullptr);
    CHECK(cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Cooked) == nullptr);
    CHECK(cache.FindKeyMemo(FixedId(LeafFirst), ClassDefaultsConfiguration::Editor) == nullptr);

    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    REQUIRE(
        scene.Collect(cache, Holder, input, &failure, nullptr, ClassDefaultsConfiguration::Cooked));
    CHECK(!(input.rootKey == editorFirst));
    CHECK(cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Editor) == nullptr);
    CHECK(scene.RootKey(cache, Holder) == editorFirst);

    // 저장(Forget 없음): 잎 contentRevision만 바꿔도 키가 바뀐다.
    REQUIRE(scene.Touch(LeafFirst));
    const ContentHash touched = scene.RootKey(cache, Holder);
    CHECK(!(touched == editorFirst));
    const PrefabKeyMemo* memo =
        cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Editor);
    REQUIRE(memo != nullptr);
    bool leafCurrent = false;
    for (const PrefabKeyMemoDependency& dependency : memo->dependencies) {
        leafCurrent = leafCurrent ||
                      (dependency.asset == FixedId(LeafFirst) &&
                       dependency.contentRevision == scene.Mutable(LeafFirst)->contentRevision);
    }

    CHECK(leafCurrent);

    // 의존 Forget·자기 Forget.
    cache.Forget(FixedId(LeafFirst));
    CHECK(cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Editor) == nullptr);
    CHECK(scene.RootKey(cache, Holder) == touched);
    cache.Forget(FixedId(Holder));
    CHECK(cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Editor) == nullptr);

    // 실패 로그 기록.
    const AssetId root = FixedId(Holder);
    const AssetId related = FixedId(Missing);
    CHECK(cache.NoteFirstFailure(root, AssetDiagnosticCode::PrefabMissingNested, related));
    CHECK(!cache.NoteFirstFailure(root, AssetDiagnosticCode::PrefabMissingNested, related));
    CHECK(
        cache.NoteFirstFailure(root, AssetDiagnosticCode::PrefabMissingNested, FixedId(LeafFirst)));
    cache.Forget(related);
    CHECK(cache.NoteFirstFailure(root, AssetDiagnosticCode::PrefabMissingNested, related));
    cache.Forget(root);
    CHECK(cache.NoteFirstFailure(root, AssetDiagnosticCode::PrefabMissingNested, related));

    // 자기가 의존에 없는 메모는 넣지 않는다.
    PrefabKeyMemo orphan(scene.env.allocator);
    CHECK(!cache.RememberKeyMemo(root, Move(orphan)));
}

// 입력 모으기다: 마름모(R → 왼·오 → 잎)는 AssetId마다 항목 하나(뿌리 먼저)이고 잎은 머리 1 +
// 입력 1번만 연다. 캐시에 원형이 있는 잎은 원형 항목이고 입력을 복사하지 않는다. 기억한 실패는 그
// 오류·진단이다. 중첩만 prefab의 입력은 본문 없이 구성 칸의 깊은 사본이고, 평범한 해석
// (GetPrefabArchetype·ResolvePrefabArchetype)은 구성 칸을 계약 위반 InvalidArgument로 거부하며
// 조회 길(GetPrefabArchetypeById)이 펼친다(15.26절).
TEST(PrefabResolve_CollectsEachInputOnce) {
    ResolveScene scene("prefab-resolve-collect");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Empty(DiamondLeft));
    REQUIRE(scene.AddNested(DiamondLeft, LeafFirst, FirstInstance));
    REQUIRE(scene.Empty(DiamondRight));
    REQUIRE(scene.AddNested(DiamondRight, LeafFirst, FirstInstance));
    REQUIRE(scene.Empty(DiamondRoot));
    REQUIRE(scene.AddNested(DiamondRoot, DiamondLeft, FirstInstance));
    REQUIRE(scene.AddNested(DiamondRoot, DiamondRight, SecondInstance));

    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        Counting counting(scene.env.allocator, {});
        REQUIRE(scene.Collect(cache, DiamondRoot, input, &failure, &counting));
        REQUIRE(input.entries.Size() == 4);
        CHECK(input.entries[0].asset == FixedId(DiamondRoot));
        // 편집기 공급의 Name pool(편집 패키지 Registry의 pool)을 걷기가 입력에 옮긴다(감싼 공급도
        // 그대로 넘긴다 — 15.16절).
        CHECK(input.names != nullptr);
        CHECK(input.names == scene.source.set->Registry().Names());
        CHECK(counting.Count(LeafFirst) == 2);
        for (const PrefabResolveEntry& entry : input.entries) {
            CHECK(entry.input.Get() != nullptr);
            CHECK(entry.archetype.Get() == nullptr);
        }

        // 중첩만 prefab 입력: 본문 없음, 구성 칸 깊은 사본.
        const PrefabResolveEntry* root = EntryOf(input, DiamondRoot);
        REQUIRE(root != nullptr);
        const PrefabArchetypeInput& copied = *root->input;
        const PrefabAsset* asset = scene.Mutable(DiamondRoot);
        CHECK(copied.objectCount == 0);
        CHECK(copied.body.Size() == 0);
        REQUIRE(copied.nested.Size() == 2);
        CHECK(copied.nested.Data() != asset->nested.Data());
        CHECK(copied.nested[0].prefab.asset == FixedId(DiamondLeft));
        CHECK(copied.nested[1].instanceGuid == SecondInstance);
        CHECK(copied.contentRevision == asset->contentRevision);

        // 평범한 해석·지금 길은 구성 칸 있는 입력을 계약 위반으로 거부한다(15.26절).
        CHECK(HasPrefabComposition(*input.entries[0].input));
        auto resolved = ResolvePrefabArchetype(scene.env.allocator, scene.env.types,
                                               ClassDefaultsConfiguration::Editor,
                                               Move(*input.entries[0].input), &failure);
        REQUIRE(!resolved);
        CHECK(resolved.Error() == ErrorCode::InvalidArgument);
        const Package* package = nullptr;
        {
            auto opened = scene.set->Open(FixedId(DiamondRoot));
            REQUIRE(opened);
            package = Pointer<Package>(scene.set->Registry(), opened.Value());
        }

        REQUIRE(package != nullptr);
        auto composed = GetPrefabArchetype(cache, scene.env.allocator, scene.env.types,
                                           ClassDefaultsConfiguration::Editor, *package, *asset,
                                           FixedId(DiamondRoot), &failure);
        REQUIRE(!composed);
        CHECK(composed.Error() == ErrorCode::InvalidArgument);
        CHECK(cache.Size() == 0);

        // 조회 길은 걷고 펼친다: 뿌리(노드 둘 — 왼·오 아래 잎 하나씩)와 안쪽 원형 셋이 캐시에 든다.
        auto expanded = GetPrefabArchetypeById(
            cache, scene.EditorSources(cache), scene.env.allocator, scene.env.types,
            ClassDefaultsConfiguration::Editor, FixedId(DiamondRoot), &failure);
        REQUIRE(expanded);
        CHECK(expanded.Value()->NodeCount() == 2);
        CHECK(expanded.Value()->Asset() == FixedId(DiamondRoot));
        CHECK(cache.Size() == 4);
        CHECK(cache.Find(FixedId(DiamondRoot), expanded.Value()->ResolvedRevision()).Get() ==
              expanded.Value().Get());
    }
    {
        // 캐시 적중 잎: 원형 항목, 입력 복사 없음(머리 1번만).
        PrefabArchetypeCache cache(scene.env.allocator);
        PrefabEditorArchetypes& source = scene.source;
        source.cache = &cache;
        auto leaf =
            MakePrefabPlacementArchetypes(source).resolve(FixedId(LeafFirst), &failure, &source);
        REQUIRE(leaf);
        Counting counting(scene.env.allocator, {});
        REQUIRE(scene.Collect(cache, DiamondLeft, input, &failure, &counting));
        const PrefabResolveEntry* hit = EntryOf(input, LeafFirst);
        REQUIRE(hit != nullptr);
        CHECK(hit->archetype.Get() == leaf.Value().archetype.Get());
        CHECK(hit->input.Get() == nullptr);
        CHECK(counting.Count(LeafFirst) == 1);
    }
    {
        // 기억한 실패.
        PrefabArchetypeCache cache(scene.env.allocator);
        REQUIRE(cache.RememberFailure(FixedId(LeafFirst), scene.LeafKey(LeafFirst),
                                      ErrorCode::CorruptData, AssetDiagnosticCode::CorruptPackage));
        auto remembered = scene.Collect(cache, DiamondLeft, input, &failure);
        REQUIRE(!remembered);
        CHECK(remembered.Error() == ErrorCode::CorruptData);
        CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
        CHECK(failure.asset == FixedId(LeafFirst));
        CHECK(input.entries.IsEmpty());
    }
}

// 걷기 순서가 메모와 어긋나면 메모를 조용히 버리고 처음 만남으로 걷는다: Holder(잎 중첩)를 걸어
// 메모를 남기고 잎을 다시 저장한 뒤, 잎을 먼저 중첩한 OrderRoot를 걸면 잎이 먼저 끝나 Holder 메모의
// 잎 키와 다르다. 결과 키는 새 캐시로 건 키와 같고 Holder 메모는 지금 잎으로 다시 남는다.
TEST(PrefabRevision_KeyMemoDroppedWhenWalkOrderDisagrees) {
    ResolveScene scene("prefab-resolve-order");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Empty(Holder));
    REQUIRE(scene.AddNested(Holder, LeafFirst, FirstInstance));
    REQUIRE(scene.Empty(OrderRoot));
    REQUIRE(scene.AddNested(OrderRoot, LeafFirst, FirstInstance));
    REQUIRE(scene.AddNested(OrderRoot, Holder, SecondInstance));

    PrefabArchetypeCache cache(scene.env.allocator);
    const ContentHash holderFirst = scene.RootKey(cache, Holder);
    REQUIRE(scene.Resave(LeafFirst, ChangedScore));
    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    REQUIRE(scene.Collect(cache, OrderRoot, input, &failure));
    const PrefabResolveEntry* holder = EntryOf(input, Holder);
    REQUIRE(holder != nullptr);
    CHECK(!(holder->key == holderFirst));
    {
        PrefabArchetypeCache fresh(scene.env.allocator);
        CHECK(scene.RootKey(fresh, OrderRoot) == input.rootKey);
        CHECK(scene.RootKey(fresh, Holder) == holder->key);
    }

    const PrefabKeyMemo* memo =
        cache.FindKeyMemo(FixedId(Holder), ClassDefaultsConfiguration::Editor);
    REQUIRE(memo != nullptr);
    bool leafCurrent = false;
    for (const PrefabKeyMemoDependency& dependency : memo->dependencies) {
        leafCurrent = leafCurrent ||
                      (dependency.asset == FixedId(LeafFirst) &&
                       dependency.contentRevision == scene.Mutable(LeafFirst)->contentRevision);
    }

    CHECK(leafCurrent);
}

// 2단계 복사가 낡은 메모를 잡으면 처음부터 한 번 더 걷는다:
// - 대조를 끈 공급(게임 형태)은 다시 저장을 메모로 놓친다 — 1차는 메모만 옮기고(머리 with 없음)
//   복사에서 잎이 어긋나 다시 걷는다(잎 with 1 + 2). 결과 키는 새 캐시 키와 같다.
// - 걷는 사이 잎이 한 번 바뀌면(2단계 복사 때) 다시 걸어 성공한다.
// - 걸을 때마다 바뀌면 Busy다(입력 비움).
TEST(PrefabResolve_StaleMemoWalksAgainOnce) {
    ResolveScene scene("prefab-resolve-stale");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Empty(Holder));
    REQUIRE(scene.AddNested(Holder, LeafFirst, FirstInstance));

    PrefabResolveInput input(scene.env.allocator);
    AssetDiagnostic failure;
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        (void)scene.RootKey(cache, Holder);
        REQUIRE(scene.Resave(LeafFirst, ChangedScore));
        PrefabResolveSources unchecked = scene.EditorSources(cache);
        unchecked.memoRevisionsMayChange = false;
        Counting counting(scene.env.allocator, unchecked);
        REQUIRE(CollectPrefabResolveInput(counting.Sources(), cache, scene.env.allocator,
                                          scene.env.types, ClassDefaultsConfiguration::Editor,
                                          FixedId(Holder), input, &failure));
        CHECK(counting.Count(LeafFirst) == 3);
        CHECK(counting.Count(Holder) == 3);
        PrefabArchetypeCache fresh(scene.env.allocator);
        CHECK(scene.RootKey(fresh, Holder) == input.rootKey);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        Touching touching(scene, scene.EditorSources(cache), LeafFirst, SecondCall);
        REQUIRE(CollectPrefabResolveInput(touching.Sources(), cache, scene.env.allocator,
                                          scene.env.types, ClassDefaultsConfiguration::Editor,
                                          FixedId(Holder), input, &failure));
        CHECK(touching.calls == SecondCall * 2);
        CHECK(input.entries.Size() == 2);
        PrefabArchetypeCache fresh(scene.env.allocator);
        CHECK(scene.RootKey(fresh, Holder) == input.rootKey);
    }
    {
        PrefabArchetypeCache cache(scene.env.allocator);
        Touching touching(scene, scene.EditorSources(cache), LeafFirst, Touching::EveryCall);
        auto busy = CollectPrefabResolveInput(touching.Sources(), cache, scene.env.allocator,
                                              scene.env.types, ClassDefaultsConfiguration::Editor,
                                              FixedId(Holder), input, &failure);
        REQUIRE(!busy);
        CHECK(busy.Error() == ErrorCode::Busy);
        CHECK(failure.error == ErrorCode::Busy);
        CHECK(input.entries.IsEmpty());
    }
}

// 저장 전 판정 걷기의 키 출력(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G6 — PA1f3b3):
// 잎 둘을 세 번(같은 잎 두 번) 중첩한 Holder를 저장된 칸 그대로 걸으면 뿌리 키가 조회 걷기 키와
// 같고 자식 행이 nested 차례·각 잎 키다. 기준(Variant)과 추가 중첩을 더한 뿌리 값이면 자식 행이
// 기준 → nested → overrides.added 차례이고 뿌리 키가 그 키들로 센 값이다. 중첩 배치의 추가 중첩은
// 끝 행이다. 걷기 도중 실패와 공급 없음은 비운다.
TEST(PrefabResolve_ChainKeys) {
    ResolveScene scene("prefab-resolve-chain-keys");
    REQUIRE(scene.ready);
    REQUIRE(scene.Leaf(LeafFirst, FirstScore));
    REQUIRE(scene.Leaf(LeafSecond, SecondScore));
    REQUIRE(scene.Empty(Variant));
    REQUIRE(scene.MakeVariant(Variant, LeafFirst));
    REQUIRE(scene.Empty(Holder));
    REQUIRE(scene.AddNested(Holder, LeafFirst, FirstInstance));
    REQUIRE(scene.AddNested(Holder, LeafSecond, SecondInstance));
    REQUIRE(scene.AddNested(Holder, LeafFirst, ThirdInstance));
    const ContentHash first = scene.LeafKey(LeafFirst);
    const ContentHash second = scene.LeafKey(LeafSecond);
    ContentHash variantKey{};
    ContentHash holderKey{};
    {
        PrefabArchetypeCache fresh(scene.env.allocator);
        variantKey = scene.RootKey(fresh, Variant);
        holderKey = scene.RootKey(fresh, Holder);
    }

    Allocator& allocator = scene.env.allocator;
    PrefabArchetypeCache cache(allocator);
    const PrefabResolveSources sources = scene.EditorSources(cache);
    const PrefabAsset* holder = scene.Mutable(Holder);
    REQUIRE(holder != nullptr);
    const PrefabChainRoot stored{
        FixedId(Holder),          holder->contentRevision,       holder->objectCount,
        holder->bodyTypes.View(), holder->bodySubobjects.View(), AssetId{},
        &holder->overrides,       holder->nested.View()};
    PrefabChainKeys keys(allocator);
    REQUIRE(CheckPrefabResolveChain(sources, allocator, scene.env.types,
                                    ClassDefaultsConfiguration::Editor, stored, nullptr, &keys));
    CHECK(keys.root == holderKey);
    REQUIRE(keys.children.Size() == 3);
    const uint64 storedOrder[] = {LeafFirst, LeafSecond, LeafFirst};
    for (usize index = 0; index < keys.children.Size(); ++index) {
        const PrefabChainChild& child = keys.children[index];
        CHECK(child.asset == FixedId(storedOrder[index]) && !child.base);
        CHECK(child.key == (storedOrder[index] == LeafFirst ? first : second));
    }

    PrefabOverrideSet added(allocator);
    REQUIRE(ResolveScene::FillAddedNested(added, LeafSecond));
    PrefabChainRoot composed = stored;
    composed.base = FixedId(Variant);
    composed.overrides = &added;
    REQUIRE(CheckPrefabResolveChain(sources, allocator, scene.env.types,
                                    ClassDefaultsConfiguration::Editor, composed, nullptr, &keys));
    REQUIRE(keys.children.Size() == 5);
    CHECK(keys.children[0].asset == FixedId(Variant) && keys.children[0].base);
    CHECK(keys.children[0].key == variantKey);
    const uint64 composedOrder[] = {LeafFirst, LeafSecond, LeafFirst, LeafSecond};
    for (usize index = 0; index < 4; ++index) {
        const PrefabChainChild& child = keys.children[index + 1];
        CHECK(child.asset == FixedId(composedOrder[index]) && !child.base);
        CHECK(child.key == (composedOrder[index] == LeafFirst ? first : second));
    }

    const ContentHash referenced[] = {first, second, first, second};
    PrefabResolveKeyInput input{holder->contentRevision, holder->objectCount,
                                holder->bodyTypes.View(), holder->bodySubobjects.View()};
    input.baseKey = &variantKey;
    input.referencedKeys = referenced;
    auto expected = ComputePrefabResolvedRevision(allocator, scene.env.types,
                                                  ClassDefaultsConfiguration::Editor, input);
    REQUIRE(expected);
    CHECK(keys.root == expected.Value());

    // 걷기 도중 실패(없는 prefab을 추가 중첩) — 키를 비운다.
    PrefabOverrideSet missing(allocator);
    REQUIRE(ResolveScene::FillAddedNested(missing, Missing));
    PrefabChainRoot broken = stored;
    broken.overrides = &missing;
    auto failed =
        CheckPrefabResolveChain(sources, allocator, scene.env.types,
                                ClassDefaultsConfiguration::Editor, broken, nullptr, &keys);
    REQUIRE(!failed);
    CHECK(keys.children.IsEmpty() && keys.root == ContentHash{});

    // 중첩 배치 overrides.added 중첩은 끝 행이다(nested[1] = LeafSecond 안에 LeafFirst).
    PrefabAsset* mutableHolder = scene.Mutable(Holder);
    REQUIRE(mutableHolder != nullptr);
    REQUIRE(ResolveScene::FillAddedNested(mutableHolder->nested[1].overrides, LeafFirst));
    REQUIRE(CheckPrefabResolveChain(sources, allocator, scene.env.types,
                                    ClassDefaultsConfiguration::Editor, composed, nullptr, &keys));
    REQUIRE(keys.children.Size() == 6);
    CHECK(keys.children[5].asset == FixedId(LeafFirst) && !keys.children[5].base);
    CHECK(keys.children[5].key == first);
    CHECK(keys.children[4].asset == FixedId(LeafSecond));
    const ContentHash nestedAdded[] = {first, second, first, second, first};
    input.referencedKeys = nestedAdded;
    auto withNestedAdded = ComputePrefabResolvedRevision(allocator, scene.env.types,
                                                         ClassDefaultsConfiguration::Editor, input);
    REQUIRE(withNestedAdded);
    CHECK(keys.root == withNestedAdded.Value());

    // 공급 없음 InvalidArgument — 키를 비운다.
    const PrefabResolveSources none;
    auto refused =
        CheckPrefabResolveChain(none, allocator, scene.env.types,
                                ClassDefaultsConfiguration::Editor, stored, nullptr, &keys);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
    CHECK(keys.children.IsEmpty() && keys.root == ContentHash{});
}

} // namespace prefab_resolve_tests_file
