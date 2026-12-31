#include <AssetRuntime/AssetDiagnosticCode.h>
#include <World/SceneComponent.h>
#include "PrefabExpandTestScene.h"

// 층 원형 시험이다(Docs/Design/Prefab/14-Pf6e3AddedNested.ko.md 15.29.15·15.29.16절 PF6e3a):
// 편집기가 기준 원형 위에 추가 중첩 G마다 그 펼친 원형을 접두 [G] 층으로 붙인 원형 하나를 만들고
// 평범한 추적 spawn에 넘긴다. 모양(노드·경로·Entity·기준 표지·층 표)과 계약 위반, 깊이 한도, 캐시
// 거부, 같은 variant 집합의 게임 펼침과 같은 spawn 결과, spawn 계약을 본다. 공용 장면은
// PrefabExpandTestScene.h다.
using namespace rocks;
using world_fixture::PrefabOverrideActor;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SubobjectActor;

namespace prefab_layered_tests_file {

using namespace rocks::prefab_expand_test_support;

// 층 원형 시험의 기준 prefab이다.
constexpr AssetId LayeredBase{Guid{0x4c41594552420000ull, 1}};
// Inner와 같은 본문의 다른 prefab이다(중첩 prefab만 다른 모양 비교).
constexpr AssetId TwinInnerAsset{Guid{0x4c41594552420000ull, 2}};
// 셋째 추가 중첩 G다(G1·G2는 AddedNestedOuter·AddedNestedInner).
constexpr Guid AddedNestedThird{0x4144444e54000000ull, 3};
// 층 원형 추적 spawn의 instanceGuid다.
constexpr Guid LayeredInstance{0x4c41594552490000ull, 1};
constexpr Guid LayeredSecondInstance{0x4c41594552490000ull, 2};
// 깊이 사슬 prefab id의 high 값이다(Chain(k)는 Chain(k − 1)을 중첩한다 — Chain(1)은 Inner).
constexpr uint64 ChainHigh = 0x434841494e000000ull;
// 깊이 사슬 해석 키 tag의 시작이다(다른 시험 키 tag와 겹치지 않는다).
constexpr uint8 ChainKeyBase = 40;
// 월드 행렬 비교 허용 오차다(같은 곱을 두 인스턴스에서 다시 센 반올림).
constexpr double MatrixTolerance = 1.0e-9;

AssetId ChainAsset(uint32 height) noexcept {
    return AssetId{Guid{ChainHigh + height, height}};
}

// 입력 하나의 해석 원형이다(실패는 시험 실패 — 빈 원형).
SharedPtr<const PrefabArchetype>
Resolved(ExpandScene& scene, InputBuilder& builder,
         ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor) noexcept {
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    if (!Resolve(scene, builder, out, failure, configuration)) {
        CHECK(false);
        return {};
    }

    return out.root;
}

// roots 본문 prefab asset의 평범한 원형이다.
SharedPtr<const PrefabArchetype>
Plain(ExpandScene& scene, Span<const ObjectHandle> roots, AssetId asset,
      ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor) noexcept {
    InputBuilder builder(scene, asset);
    builder.Add(scene.PlainInput(roots, asset));
    return Resolved(scene, builder, configuration);
}

// height단 중첩 사슬의 원형이다(경로 길이 height — 맨 안은 Inner).
SharedPtr<const PrefabArchetype> Chain(ExpandScene& scene, Span<const ObjectHandle> innerRoots,
                                       uint32 height) noexcept {
    InputBuilder builder(scene, ChainAsset(height));
    for (uint32 level = height; level >= 1; --level) {
        auto input = scene.Composite(ChainAsset(level), static_cast<uint8>(ChainKeyBase + level));
        CHECK(input->nested.TryPushBack(
            scene.Nested(NestedFirst, level == 1 ? InnerAsset : ChainAsset(level - 1))));
        builder.Add(Move(input));
    }

    builder.Add(scene.PlainInput(innerRoots, InnerAsset));
    return Resolved(scene, builder);
}

Result<SharedPtr<const PrefabArchetype>> Layer(ExpandScene& scene,
                                               const SharedPtr<const PrefabArchetype>& base,
                                               const PrefabOverrideSet& set,
                                               Span<const SharedPtr<const PrefabArchetype>> nested,
                                               AssetDiagnostic* failure = nullptr) noexcept {
    return MakePrefabLayeredArchetype(scene.allocator, scene.types, &scene.names, base, set, nested,
                                      nullptr, failure);
}

// 추적(또는 아닌) spawn이다(instance가 0이면 새로 발급).
Result<PrefabSpawnResult> SpawnWith(ExpandScene& scene,
                                    const SharedPtr<const PrefabArchetype>& archetype,
                                    const PrefabOverrideSet* set, Span<ObjectHandle> nodes,
                                    Guid instance, bool tracked = true,
                                    AssetDiagnostic* failure = nullptr,
                                    Array<PrefabSpawnedNode>* added = nullptr) noexcept {
    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.overrides = set;
    params.tracked = tracked;
    params.instanceGuid = instance;
    return SpawnPrefabArchetype(*scene.prefabs, archetype, params, nodes, added, failure);
}

// 참조를 늘 number로 쓰는 Record 번호 콜백이다(기증 Actor의 참조 값을 그 주소로 옮긴다).
struct FixedNumber {
    uint32 number = 0;

    static Result<uint32> Of(ObjectHandle, bool, void* user) noexcept {
        return Result<uint32>::Success(static_cast<FixedNumber*>(user)->number);
    }
};

Result<Array<uint8>> NumberedRecord(ExpandScene& scene, ObjectHandle donor,
                                    FixedNumber& number) noexcept {
    ObjectRecordReferences references;
    references.number = &FixedNumber::Of;
    references.user = &number;
    return EncodeObjectRecord(scene.allocator, scene.source->Objects(), scene.source->Access(),
                              donor, references);
}

// target World Actor의 Entity ID다.
Guid EntityIn(ExpandScene& scene, ObjectHandle actor) noexcept {
    auto entity = scene.target->With<Actor>(
        actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    CHECK(entity);
    return entity ? entity.Value() : Guid{};
}

ObjectHandle PartnerIn(ExpandScene& scene, ObjectHandle actor) noexcept {
    auto partner = scene.target->With<PrefabOverrideActor>(
        actor, [](PrefabOverrideActor& value) noexcept { return value.partner.Handle(); });
    CHECK(partner);
    return partner ? partner.Value() : ObjectHandle{};
}

// target World Actor root component의 월드 행렬이다.
Mat4d RootMatrix(ExpandScene& scene, ObjectHandle actor) noexcept {
    auto root = scene.target->With<Actor>(
        actor, [](Actor& value) noexcept { return value.RootComponent(); });
    CHECK(root && !root.Value().IsNull());
    if (!root || root.Value().IsNull()) {
        return Mat4d();
    }

    auto matrix = scene.target->With<SceneComponent>(
        root.Value(), [](SceneComponent& value) noexcept { return value.WorldMatrix(); });
    CHECK(matrix);
    return matrix ? matrix.Value() : Mat4d();
}

bool NearMatrix(const Mat4d& a, const Mat4d& b) noexcept {
    for (usize index = 0; index < 16; ++index) {
        const double delta = a.m[index] - b.m[index];
        if (delta > MatrixTolerance || delta < -MatrixTolerance) {
            return false;
        }
    }

    return true;
}

// 원형 archetype의 (path, node) 노드 handle이다(없거나 만들지 않았으면 null).
ObjectHandle NodeIn(const PrefabArchetype& archetype, Span<const ObjectHandle> nodes,
                    Span<const Guid> path, Guid node) noexcept {
    auto found = archetype.FindNode(path, node);
    return found ? nodes[found.Value()] : ObjectHandle{};
}

// 층 원형 모양(15.29.15절 2–5): 기준 + 같은 prefab Inner를 두 번(G1·G2 — 경로로 갈림) + 구성 prefab
// Mid(G3 — 층 경로 [G3, M]). 노드 = 기준 → 층 순서, NodeEntity = 주소 Entity, 층 경로 행 transform
// = G의 transform, Asset()·ResolvedRevision() = 기준, LayeredNested() = 층 표, 진단 없음. 캐시
// Insert는 층 원형을 거부한다. 계약 위반(수·에셋·Cooked·층 원형 입력·같은 prefab 두
// 키·NestedInstance 없음· null)은 InvalidArgument이고 진단 asset은 기준이다. 기준 노드 NodeGuid =
// G는 해석이 PrefabDuplicateNodeGuid로 거부하고 진단 asset이 가상 뿌리가 아닌 기준이다.
TEST(PrefabLayered_ArchetypeShape) {
    ExpandScene scene(31);
    REQUIRE(scene.Ready());
    const ObjectHandle kept = scene.Scored(BaseScore);
    const Guid keptNode = scene.NodeOf(kept);
    const ObjectHandle baseRoots[] = {kept};
    const ObjectHandle leaf = scene.Scored(MiddleScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle innerRoots[] = {leaf};
    const ObjectHandle other = scene.Scored(TopScore);
    const ObjectHandle otherRoots[] = {leaf, other};

    auto base = Plain(scene, baseRoots, LayeredBase);
    auto inner = Plain(scene, innerRoots, InnerAsset);
    SharedPtr<const PrefabArchetype> mid;
    {
        InputBuilder builder(scene, MidAsset);
        auto midInput = scene.Composite(MidAsset, 6);
        REQUIRE(midInput->nested.TryPushBack(scene.Nested(NestedInner, InnerAsset)));
        builder.Add(Move(midInput));
        builder.Add(scene.PlainInput(innerRoots, InnerAsset));
        mid = Resolved(scene, builder);
    }

    REQUIRE(base && inner && mid);
    SetBuilder builder(scene.allocator);
    REQUIRE(builder.AddNested(AddedNestedOuter, InnerAsset, NestedOffset) != 0);
    REQUIRE(builder.AddNested(AddedNestedInner, InnerAsset, InnerOffset) != 0);
    REQUIRE(builder.AddNested(AddedNestedThird, MidAsset) != 0);
    const SharedPtr<const PrefabArchetype> nested[] = {inner, inner, mid};
    AssetDiagnostic failure;
    auto made = Layer(scene, base, builder.set, nested, &failure);
    REQUIRE(made);
    const PrefabArchetype& layered = *made.Value();
    CHECK(layered.Asset() == LayeredBase);
    CHECK(layered.ResolvedRevision() == base->ResolvedRevision());
    CHECK(layered.Configuration() == ClassDefaultsConfiguration::Editor);
    REQUIRE(layered.NodeCount() == 4);
    CHECK(layered.NodeEntity(0) == keptNode);
    const Guid firstStep[] = {AddedNestedOuter};
    const Guid secondStep[] = {AddedNestedInner};
    const Guid thirdStep[] = {AddedNestedThird, NestedInner};
    auto first = layered.FindNode(Span<const Guid>(firstStep, 1), leafNode);
    auto second = layered.FindNode(Span<const Guid>(secondStep, 1), leafNode);
    auto third = layered.FindNode(Span<const Guid>(thirdStep, 2), leafNode);
    REQUIRE(first && second && third);
    CHECK(first.Value() == 1 && second.Value() == 2 && third.Value() == 3);
    CHECK(layered.NodeEntity(first.Value()) == DerivePrefabEntityId(AddedNestedOuter, leafNode));
    CHECK(layered.NodeEntity(second.Value()) == DerivePrefabEntityId(AddedNestedInner, leafNode));
    CHECK(layered.NodeEntity(third.Value()) ==
          DerivePrefabEntityId(AddedNestedThird, DerivePrefabEntityId(NestedInner, leafNode)));
    const PrefabArchetypePath& firstRow = layered.Paths()[layered.NodePaths()[first.Value()]];
    const PrefabArchetypePath& secondRow = layered.Paths()[layered.NodePaths()[second.Value()]];
    REQUIRE(firstRow.transforms.Size() == 1 && secondRow.transforms.Size() == 1);
    CHECK(firstRow.transforms[0].translation.x == NestedOffset);
    CHECK(secondRow.transforms[0].translation.x == InnerOffset);
    CHECK(layered.Paths()[layered.NodePaths()[third.Value()]].path.Size() == 2);
    // 경로 행 끝 중첩 prefab(편집기 추가 중첩 흡수 판정 — 19-Pf7c2Apply): 0번은 빈 id, 층 접두
    // 행은 층 원형, 층 안 행은 그 원형 행의 것이다.
    CHECK(layered.Paths()[0].prefab.IsNull());
    CHECK(firstRow.prefab == InnerAsset && secondRow.prefab == InnerAsset);
    CHECK(layered.Paths()[layered.NodePaths()[third.Value()]].prefab == InnerAsset);
    bool midRow = false;
    for (const PrefabArchetypePath& row : layered.Paths()) {
        midRow = midRow || (row.path.Size() == 1 && row.path[0] == AddedNestedThird &&
                            row.prefab == MidAsset);
    }

    CHECK(midRow);
    CHECK(mid->Paths()[mid->NodePaths()[0]].prefab == InnerAsset);
    // 중첩 prefab만 다른 두 층 원형은 모양이 다르고, 같은 재료로 다시 만든 것은 같다.
    {
        auto twin = Plain(scene, innerRoots, TwinInnerAsset);
        REQUIRE(twin);
        SetBuilder one(scene.allocator);
        SetBuilder other(scene.allocator);
        REQUIRE(one.AddNested(AddedNestedOuter, InnerAsset, NestedOffset) != 0);
        REQUIRE(other.AddNested(AddedNestedOuter, TwinInnerAsset, NestedOffset) != 0);
        const SharedPtr<const PrefabArchetype> innerLayer[] = {inner};
        const SharedPtr<const PrefabArchetype> twinLayer[] = {twin};
        auto left = Layer(scene, base, one.set, innerLayer, nullptr);
        auto again = Layer(scene, base, one.set, innerLayer, nullptr);
        auto right = Layer(scene, base, other.set, twinLayer, nullptr);
        REQUIRE(left && again && right);
        auto differs = SamePrefabArchetypeShape(scene.allocator, *left.Value(), *right.Value());
        auto matches = SamePrefabArchetypeShape(scene.allocator, *left.Value(), *again.Value());
        REQUIRE(differs && matches);
        CHECK(!differs.Value());
        CHECK(matches.Value());
    }

    CHECK(layered.MaxNestingHeight() == 2);
    CHECK(layered.ResolveIssues().IsEmpty());
    const Span<const PrefabLayeredNested> table = layered.LayeredNested();
    REQUIRE(table.Size() == 3);
    CHECK(table[0].node == AddedNestedOuter && table[0].prefab == InnerAsset);
    CHECK(table[0].transform.translation.x == NestedOffset);
    CHECK(table[1].node == AddedNestedInner && table[1].transform.translation.x == InnerOffset);
    CHECK(table[2].node == AddedNestedThird && table[2].prefab == MidAsset);
    CHECK(base->LayeredNested().IsEmpty());
    CHECK(MatchPrefabLayeredNested(table, builder.set));

    // 캐시는 층 원형을 받지 않는다(키가 층을 담지 않는다 — lease spawn은 캐시 원형만 쓴다).
    {
        auto inserted = scene.cache.Insert(made.Value());
        CHECK(!inserted && inserted.Error() == ErrorCode::InvalidArgument);
        CHECK(scene.cache.Size() == 0);
    }

    auto refused = [&](const SharedPtr<const PrefabArchetype>& from, const PrefabOverrideSet& set,
                       Span<const SharedPtr<const PrefabArchetype>> layers,
                       NamePool* names) noexcept {
        AssetDiagnostic diagnostic;
        auto result = MakePrefabLayeredArchetype(scene.allocator, scene.types, names, from, set,
                                                 layers, nullptr, &diagnostic);
        return !result && result.Error() == ErrorCode::InvalidArgument &&
               diagnostic.error == ErrorCode::InvalidArgument &&
               diagnostic.asset == (from ? from->Asset() : AssetId{});
    };
    {
        const SharedPtr<const PrefabArchetype> fewer[] = {inner, inner};
        CHECK(refused(base, builder.set, fewer, &scene.names));
        const SharedPtr<const PrefabArchetype> swapped[] = {inner, mid, inner};
        CHECK(refused(base, builder.set, swapped, &scene.names));
        CHECK(refused(base, builder.set, nested, nullptr));
        CHECK(refused(SharedPtr<const PrefabArchetype>(), builder.set, nested, &scene.names));
        CHECK(refused(made.Value(), builder.set, nested, &scene.names));
        auto otherInner = Plain(scene, otherRoots, InnerAsset);
        REQUIRE(otherInner);
        CHECK(!(otherInner->ResolvedRevision() == inner->ResolvedRevision()));
        const SharedPtr<const PrefabArchetype> twoKeys[] = {inner, otherInner, mid};
        CHECK(refused(base, builder.set, twoKeys, &scene.names));
        const SharedPtr<const PrefabArchetype> none[] = {inner};
        CHECK(refused(base, PrefabOverrideSet(scene.allocator), none, &scene.names));
        // 집합 검증 전의 호출(SpawnPrefabPlacement)도 짧은 주소 표를 계약 위반으로 받는다.
        PrefabOverrideSet shorter(scene.allocator);
        REQUIRE(CopyPrefabOverrideSet(builder.set, shorter));
        REQUIRE(shorter.addresses.TryPopBack());
        CHECK(refused(base, shorter, nested, &scene.names));
    }

    // 층 원형을 층으로 쓰지 않는다(LayeredBase의 층 원형을 G로 둔 집합).
    {
        SetBuilder self(scene.allocator);
        REQUIRE(self.AddNested(AddedNestedOuter, LayeredBase) != 0);
        const SharedPtr<const PrefabArchetype> layers[] = {made.Value()};
        CHECK(refused(base, self.set, layers, &scene.names));
    }

    // 기준(Editor)과 구성이 다른 층(Cooked)은 받지 않는다(16.37.3절 B9 2).
    {
        ExpandScene cooked(32);
        REQUIRE(cooked.Ready(ClassDefaultsConfiguration::Cooked));
        const ObjectHandle cookedLeaf = cooked.Scored(MiddleScore);
        const ObjectHandle cookedRoots[] = {cookedLeaf};
        auto cookedInner =
            Plain(cooked, cookedRoots, InnerAsset, ClassDefaultsConfiguration::Cooked);
        REQUIRE(cookedInner);
        CHECK(cookedInner->Configuration() == ClassDefaultsConfiguration::Cooked);
        const SharedPtr<const PrefabArchetype> layers[] = {cookedInner, inner, mid};
        CHECK(refused(base, builder.set, layers, &scene.names));
    }

    // 기준 노드 NodeGuid = G: 해석(뼈대 적용)이 거부하고 진단 asset은 가상 뿌리가 아닌 기준이다.
    {
        SetBuilder clash(scene.allocator);
        REQUIRE(clash.AddNested(keptNode, InnerAsset) != 0);
        const SharedPtr<const PrefabArchetype> layers[] = {inner};
        AssetDiagnostic diagnostic;
        auto result = Layer(scene, base, clash.set, layers, &diagnostic);
        CHECK(!result && result.Error() == ErrorCode::InvalidArgument);
        CHECK(diagnostic.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
        CHECK(diagnostic.asset == LayeredBase);
    }
}

// 층 깊이(15.29.15절 5): 층 경로는 [G] + G 안 경로라 1 + G 높이가 MaxPrefabNestingDepth면 통과,
// 하나 더 깊으면 CapacityExceeded·PrefabDepthExceeded이고 진단 asset은 기준이다.
TEST(PrefabLayered_DepthLimit) {
    ExpandScene scene(33);
    REQUIRE(scene.Ready());
    const ObjectHandle kept = scene.Scored(BaseScore);
    const ObjectHandle baseRoots[] = {kept};
    const ObjectHandle leaf = scene.Scored(MiddleScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle innerRoots[] = {leaf};
    auto base = Plain(scene, baseRoots, LayeredBase);
    auto fits = Chain(scene, innerRoots, MaxPrefabNestingDepth - 1);
    auto deep = Chain(scene, innerRoots, MaxPrefabNestingDepth);
    REQUIRE(base && fits && deep);
    CHECK(fits->MaxNestingHeight() == MaxPrefabNestingDepth - 1);
    CHECK(deep->MaxNestingHeight() == MaxPrefabNestingDepth);

    {
        SetBuilder builder(scene.allocator);
        REQUIRE(builder.AddNested(AddedNestedOuter, ChainAsset(MaxPrefabNestingDepth - 1)) != 0);
        const SharedPtr<const PrefabArchetype> layers[] = {fits};
        auto made = Layer(scene, base, builder.set, layers);
        REQUIRE(made);
        CHECK(made.Value()->MaxNestingHeight() == MaxPrefabNestingDepth);
        Guid path[MaxPrefabNestingDepth];
        path[0] = AddedNestedOuter;
        for (uint32 index = 1; index < MaxPrefabNestingDepth; ++index) {
            path[index] = NestedFirst;
        }

        CHECK(made.Value()->FindNode(Span<const Guid>(path, MaxPrefabNestingDepth), leafNode));
    }

    {
        SetBuilder builder(scene.allocator);
        REQUIRE(builder.AddNested(AddedNestedOuter, ChainAsset(MaxPrefabNestingDepth)) != 0);
        const SharedPtr<const PrefabArchetype> layers[] = {deep};
        AssetDiagnostic failure;
        auto made = Layer(scene, base, builder.set, layers, &failure);
        CHECK(!made && made.Error() == ErrorCode::CapacityExceeded);
        CHECK(failure.code == AssetDiagnosticCode::PrefabDepthExceeded);
        CHECK(failure.asset == LayeredBase);
    }
}

// 층 원형 spawn = 게임 펼침(15.29.15절 spawn 넷째 — 개정 38 M1): variant 집합 S(층 몫 값·층 노드
// 삭제·주 층 → 층 노드 SoftEntityId·강한 참조·층 노드에 붙은 추가 Object)로 층 원형 + S 추적
// spawn과 그 variant의 게임 펼침 spawn이 같은 노드 값·Entity·참조·월드 행렬을 낸다. G prefab =
// 기준 prefab이면(항목 하나) 주 층 payload X는 기준 노드, Derive(G, X)는 층 노드로 두 길에서 같다.
TEST(PrefabLayered_SpawnMatchesExpansion) {
    ExpandScene scene(34);
    REQUIRE(scene.Ready());
    // 기준: kept(SaveActor) + linked(PrefabOverrideActor).
    const ObjectHandle kept = scene.Scored(BaseScore);
    const ObjectHandle linked = scene.Author<PrefabOverrideActor>();
    const Guid keptNode = scene.NodeOf(kept);
    const Guid linkedNode = scene.NodeOf(linked);
    const ObjectHandle baseRoots[] = {kept, linked};
    // G prefab(Inner): leaf(target → gone) + sub(root 있는 SubobjectActor) + gone.
    const ObjectHandle leaf = scene.Scored(BaseScore);
    const ObjectHandle sub = scene.Author<SubobjectActor>();
    const ObjectHandle gone = scene.Scored(MiddleScore);
    const Guid leafNode = scene.NodeOf(leaf);
    const Guid subNode = scene.NodeOf(sub);
    const Guid goneNode = scene.NodeOf(gone);
    REQUIRE(scene.source->With<SaveActor>(
        leaf, [&](SaveActor& value) noexcept { value.target.entity = goneNode; }));
    const ObjectHandle innerRoots[] = {leaf, sub, gone};
    const Guid layerStep[] = {AddedNestedOuter};
    const Span<const Guid> layer(layerStep, 1);
    const Span<const Guid> main;

    // 값 기증자: 층 leaf score, 주 층 kept → 층 leaf Entity, 주 층 linked → 층 sub(강한 참조).
    auto topRecord = scene.Record(scene.Scored(TopScore));
    const ObjectHandle pointer = scene.Scored(0);
    REQUIRE(scene.source->With<SaveActor>(pointer, [&](SaveActor& value) noexcept {
        value.target.entity = DerivePrefabEntityId(AddedNestedOuter, leafNode);
    }));
    auto pointerRecord = scene.Record(pointer);
    const ObjectHandle partnerDonor = scene.Author<PrefabOverrideActor>();
    REQUIRE(scene.source->With<PrefabOverrideActor>(
        partnerDonor, [&](PrefabOverrideActor& value) noexcept {
            return scene.source->Objects().SetReference(scene.source->Access(), partnerDonor,
                                                        value.partner, sub);
        }));
    REQUIRE(topRecord && pointerRecord);

    SetBuilder builder(scene.allocator);
    const uint32 mainKept = builder.Address(keptNode);
    const uint32 mainLinked = builder.Address(linkedNode);
    const uint32 layerLeaf = builder.ArchetypeAt(layer, leafNode);
    const uint32 layerSub = builder.ArchetypeAt(layer, subNode);
    const uint32 layerGone = builder.ArchetypeAt(layer, goneNode);
    REQUIRE(builder.set.removed.TryPushBack(layerGone));
    REQUIRE(builder.AddNested(AddedNestedOuter, InnerAsset, NestedOffset) != 0);
    REQUIRE(builder.Add(PrefabAddedNodeKind::Object, layerLeaf, GeneratedType<SaveComponent>::Id(),
                        scene.Intern("Extra"), AddedComponent,
                        GeneratedType<SaveComponent>::Schema().version) != 0);
    FixedNumber number{layerSub};
    auto partnerRecord = NumberedRecord(scene, partnerDonor, number);
    REQUIRE(partnerRecord);
    builder.ValueFrom(topRecord.Value().View(), layerLeaf, FieldOf<SaveActor>("score"));
    builder.TargetFrom(pointerRecord.Value().View(), mainKept);
    builder.ValueFrom(partnerRecord.Value().View(), mainLinked,
                      FieldOf<PrefabOverrideActor>("partner"));
    builder.Version(VersionOf<SaveActor>());
    builder.Version(VersionOf<PrefabOverrideActor>());
    builder.Sort();
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, builder.set, PrefabOverrideSource::Caller));

    // 게임 펼침: variant B(기준 = LayeredBase, overrides = S)를 해석해 spawn한다.
    PrefabOverrideSet copy(scene.allocator);
    REQUIRE(CopyPrefabOverrideSet(builder.set, copy));
    auto variantInput = scene.Composite(AssetB, 2);
    variantInput->base = LayeredBase;
    variantInput->overrides = Move(copy);
    InputBuilder expand(scene, AssetB);
    expand.Add(Move(variantInput));
    expand.Add(scene.PlainInput(baseRoots, LayeredBase));
    expand.Add(scene.PlainInput(innerRoots, InnerAsset));
    auto game = Resolved(scene, expand);
    REQUIRE(game);
    Array<ObjectHandle> gameNodes(scene.allocator);
    REQUIRE(gameNodes.TryResize(game->NodeInfo().Size()));
    auto gameMade = scene.Spawn(game, gameNodes.View());
    REQUIRE(gameMade);
    const Guid gameInstance = gameMade.Value().instanceGuid;

    // 층 원형 + S 추적 spawn.
    auto base = Plain(scene, baseRoots, LayeredBase);
    auto inner = Plain(scene, innerRoots, InnerAsset);
    REQUIRE(base && inner);
    const SharedPtr<const PrefabArchetype> layers[] = {inner};
    auto layered = Layer(scene, base, builder.set, layers);
    REQUIRE(layered);
    Array<ObjectHandle> layeredNodes(scene.allocator);
    REQUIRE(layeredNodes.TryResize(layered.Value()->NodeInfo().Size()));
    Array<PrefabSpawnedNode> added(scene.allocator);
    auto layeredMade = SpawnWith(scene, layered.Value(), &builder.set, layeredNodes.View(),
                                 LayeredInstance, true, nullptr, &added);
    REQUIRE(layeredMade);
    CHECK(layeredMade.Value().instance.IsValid());

    struct Path {
        const PrefabArchetype* archetype;
        Span<const ObjectHandle> nodes;
        Guid instance;
    };
    const Path paths[] = {{game.Get(), gameNodes.View(), gameInstance},
                          {layered.Value().Get(), layeredNodes.View(), LayeredInstance}};
    Mat4d matrices[2];
    for (usize index = 0; index < 2; ++index) {
        const Path& path = paths[index];
        const ObjectHandle spawnedKept = NodeIn(*path.archetype, path.nodes, main, keptNode);
        const ObjectHandle spawnedLinked = NodeIn(*path.archetype, path.nodes, main, linkedNode);
        const ObjectHandle spawnedLeaf = NodeIn(*path.archetype, path.nodes, layer, leafNode);
        const ObjectHandle spawnedSub = NodeIn(*path.archetype, path.nodes, layer, subNode);
        REQUIRE(!spawnedKept.IsNull() && !spawnedLinked.IsNull());
        REQUIRE(!spawnedLeaf.IsNull() && !spawnedSub.IsNull());
        // 지운 층 노드는 없다(게임은 원형에서 빠지고 층 원형 spawn은 만들지 않는다).
        CHECK(NodeIn(*path.archetype, path.nodes, layer, goneNode).IsNull());
        CHECK(scene.ScoreOf(spawnedLeaf) == TopScore);
        CHECK(scene.TargetOf(spawnedLeaf) == Guid{});
        const Guid leafEntity =
            DerivePrefabEntityId(path.instance, DerivePrefabEntityId(AddedNestedOuter, leafNode));
        CHECK(EntityIn(scene, spawnedLeaf) == leafEntity);
        CHECK(scene.TargetOf(spawnedKept) == leafEntity);
        CHECK(scene.target->FindActorByEntityId(leafEntity) == spawnedLeaf);
        CHECK(EntityIn(scene, spawnedKept) == DerivePrefabEntityId(path.instance, keptNode));
        CHECK(PartnerIn(scene, spawnedLinked) == spawnedSub);
        matrices[index] = RootMatrix(scene, spawnedSub);
        CHECK(matrices[index].GetTranslation().x == NestedOffset);
    }

    CHECK(NearMatrix(matrices[0], matrices[1]));
    // 층 노드에 붙은 추가 Object: 게임은 원형 노드, 층 원형 spawn은 추가 노드 출력이다.
    CHECK(!NodeIn(*game, gameNodes.View(), main, AddedComponent).IsNull());
    ObjectHandle addedComponent;
    usize nestedSlots = 0;
    for (const PrefabSpawnedNode& node : added) {
        addedComponent = node.node == AddedComponent ? node.handle : addedComponent;
        nestedSlots += node.node == AddedNestedOuter && node.handle.IsNull() ? 1 : 0;
    }

    CHECK(!addedComponent.IsNull());
    CHECK(nestedSlots == 1);

    // G prefab = 기준 prefab: 주 층 kept → X(기준 linked), 층 kept → Derive(G, X)(층 linked).
    {
        const ObjectHandle plainDonor = scene.Scored(0);
        const ObjectHandle layerDonor = scene.Scored(0);
        REQUIRE(scene.source->With<SaveActor>(
            plainDonor, [&](SaveActor& value) noexcept { value.target.entity = linkedNode; }));
        REQUIRE(scene.source->With<SaveActor>(layerDonor, [&](SaveActor& value) noexcept {
            value.target.entity = DerivePrefabEntityId(AddedNestedInner, linkedNode);
        }));
        auto plainRecord = scene.Record(plainDonor);
        auto layerRecord = scene.Record(layerDonor);
        REQUIRE(plainRecord && layerRecord);
        const Guid sameStep[] = {AddedNestedInner};
        const Span<const Guid> sameLayer(sameStep, 1);
        SetBuilder same(scene.allocator);
        const uint32 sameMain = same.Address(keptNode);
        const uint32 sameKept = same.ArchetypeAt(sameLayer, keptNode);
        REQUIRE(same.AddNested(AddedNestedInner, LayeredBase, InnerOffset) != 0);
        same.TargetFrom(plainRecord.Value().View(), sameMain);
        same.TargetFrom(layerRecord.Value().View(), sameKept);
        same.Version(VersionOf<SaveActor>());
        same.Sort();

        PrefabOverrideSet sameCopy(scene.allocator);
        REQUIRE(CopyPrefabOverrideSet(same.set, sameCopy));
        auto sameVariant = scene.Composite(AssetC, 3);
        sameVariant->base = LayeredBase;
        sameVariant->overrides = Move(sameCopy);
        InputBuilder sameExpand(scene, AssetC);
        sameExpand.Add(Move(sameVariant));
        sameExpand.Add(scene.PlainInput(baseRoots, LayeredBase));
        auto sameGame = Resolved(scene, sameExpand);
        REQUIRE(sameGame);
        Array<ObjectHandle> sameGameNodes(scene.allocator);
        REQUIRE(sameGameNodes.TryResize(sameGame->NodeInfo().Size()));
        auto sameGameMade = scene.Spawn(sameGame, sameGameNodes.View());
        REQUIRE(sameGameMade);

        const SharedPtr<const PrefabArchetype> sameLayers[] = {base};
        auto sameLayered = Layer(scene, base, same.set, sameLayers);
        REQUIRE(sameLayered);
        CHECK(sameLayered.Value()->NodeCount() == 4);
        Array<ObjectHandle> sameNodes(scene.allocator);
        REQUIRE(sameNodes.TryResize(sameLayered.Value()->NodeInfo().Size()));
        REQUIRE(SpawnWith(scene, sameLayered.Value(), &same.set, sameNodes.View(),
                          LayeredSecondInstance));

        const Path samePaths[] = {
            {sameGame.Get(), sameGameNodes.View(), sameGameMade.Value().instanceGuid},
            {sameLayered.Value().Get(), sameNodes.View(), LayeredSecondInstance}};
        for (const Path& path : samePaths) {
            const ObjectHandle mainKeptActor = NodeIn(*path.archetype, path.nodes, main, keptNode);
            const ObjectHandle layerKeptActor =
                NodeIn(*path.archetype, path.nodes, sameLayer, keptNode);
            const ObjectHandle mainLinkedActor =
                NodeIn(*path.archetype, path.nodes, main, linkedNode);
            const ObjectHandle layerLinkedActor =
                NodeIn(*path.archetype, path.nodes, sameLayer, linkedNode);
            REQUIRE(!mainKeptActor.IsNull() && !layerKeptActor.IsNull());
            REQUIRE(!mainLinkedActor.IsNull() && !layerLinkedActor.IsNull());
            const Guid mainTarget = scene.TargetOf(mainKeptActor);
            const Guid layerTarget = scene.TargetOf(layerKeptActor);
            CHECK(mainTarget == DerivePrefabEntityId(path.instance, linkedNode));
            CHECK(layerTarget ==
                  DerivePrefabEntityId(path.instance,
                                       DerivePrefabEntityId(AddedNestedInner, linkedNode)));
            CHECK(scene.target->FindActorByEntityId(mainTarget) == mainLinkedActor);
            CHECK(scene.target->FindActorByEntityId(layerTarget) == layerLinkedActor);
        }
    }
}

// 층 원형 spawn 계약(15.29.15절 spawn): overrides 없음·추적 아님·NestedInstance 목록
// 다름(transform만· prefab만·NodeGuid만·순서·수)·Cooked 구성 PrefabWorld는 InvalidArgument(목록은
// PrefabOverridePathInvalid)이고 아무것도 spawn하지 않는다. 평범한 원형 + NestedInstance는 그대로
// Unsupported다. 맞는 집합은 spawn한다.
TEST(PrefabSpawn_LayeredArchetypeContract) {
    ExpandScene scene(35);
    REQUIRE(scene.Ready());
    const ObjectHandle kept = scene.Scored(BaseScore);
    const ObjectHandle baseRoots[] = {kept};
    const ObjectHandle leaf = scene.Scored(MiddleScore);
    const ObjectHandle innerRoots[] = {leaf};
    auto base = Plain(scene, baseRoots, LayeredBase);
    auto inner = Plain(scene, innerRoots, InnerAsset);
    REQUIRE(base && inner);
    SetBuilder one(scene.allocator);
    REQUIRE(one.AddNested(AddedNestedOuter, InnerAsset, NestedOffset) != 0);
    SetBuilder two(scene.allocator);
    REQUIRE(two.AddNested(AddedNestedOuter, InnerAsset) != 0);
    REQUIRE(two.AddNested(AddedNestedInner, InnerAsset) != 0);
    SetBuilder swapped(scene.allocator);
    REQUIRE(swapped.AddNested(AddedNestedInner, InnerAsset) != 0);
    REQUIRE(swapped.AddNested(AddedNestedOuter, InnerAsset) != 0);
    const SharedPtr<const PrefabArchetype> oneLayer[] = {inner};
    const SharedPtr<const PrefabArchetype> twoLayers[] = {inner, inner};
    auto layered = Layer(scene, base, one.set, oneLayer);
    auto layeredTwo = Layer(scene, base, two.set, twoLayers);
    REQUIRE(layered && layeredTwo);

    auto refused = [&](const SharedPtr<const PrefabArchetype>& archetype,
                       const PrefabOverrideSet* set, bool tracked, ErrorCode error,
                       AssetDiagnosticCode code) noexcept {
        AssetDiagnostic failure;
        auto made = SpawnWith(scene, archetype, set, {}, Guid{}, tracked, &failure);
        return !made && made.Error() == error && failure.code == code;
    };
    constexpr AssetDiagnosticCode PathInvalid = AssetDiagnosticCode::PrefabOverridePathInvalid;
    CHECK(refused(layered.Value(), nullptr, true, ErrorCode::InvalidArgument, PathInvalid));
    CHECK(refused(layered.Value(), &one.set, false, ErrorCode::InvalidArgument, PathInvalid));
    {
        PrefabOverrideSet moved(scene.allocator);
        REQUIRE(CopyPrefabOverrideSet(one.set, moved));
        moved.added[0].transform.translation.x = InnerOffset;
        CHECK(refused(layered.Value(), &moved, true, ErrorCode::InvalidArgument, PathInvalid));
    }

    {
        PrefabOverrideSet other(scene.allocator);
        REQUIRE(CopyPrefabOverrideSet(one.set, other));
        other.added[0].prefab.asset = MidAsset;
        CHECK(refused(layered.Value(), &other, true, ErrorCode::InvalidArgument, PathInvalid));
    }

    {
        PrefabOverrideSet renamed(scene.allocator);
        REQUIRE(CopyPrefabOverrideSet(one.set, renamed));
        renamed.addresses[0].node = AddedNestedInner;
        CHECK(refused(layered.Value(), &renamed, true, ErrorCode::InvalidArgument, PathInvalid));
    }

    CHECK(refused(layeredTwo.Value(), &swapped.set, true, ErrorCode::InvalidArgument, PathInvalid));
    CHECK(refused(layeredTwo.Value(), &one.set, true, ErrorCode::InvalidArgument, PathInvalid));
    CHECK(refused(layered.Value(), &two.set, true, ErrorCode::InvalidArgument, PathInvalid));
    // 평범한 원형의 NestedInstance는 그대로 Unsupported다(P6-D8).
    CHECK(refused(base, &one.set, true, ErrorCode::Unsupported, PathInvalid));
    CHECK(scene.SpawnedCount() == 0);

    // Cooked 구성 PrefabWorld는 Editor 층 원형을 받지 않는다(구성 불일치).
    {
        ExpandScene cooked(36);
        REQUIRE(cooked.Ready(ClassDefaultsConfiguration::Cooked));
        AssetDiagnostic failure;
        auto made = SpawnWith(cooked, layered.Value(), &one.set, {}, Guid{}, true, &failure);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
        CHECK(cooked.SpawnedCount() == 0);
    }

    auto spawned = SpawnWith(scene, layered.Value(), &one.set, {}, LayeredInstance);
    REQUIRE(spawned);
    CHECK(spawned.Value().actors.Size() == 2);
    auto spawnedTwo = SpawnWith(scene, layeredTwo.Value(), &two.set, {}, LayeredSecondInstance);
    REQUIRE(spawnedTwo);
    CHECK(spawnedTwo.Value().actors.Size() == 3);
}

} // namespace prefab_layered_tests_file
