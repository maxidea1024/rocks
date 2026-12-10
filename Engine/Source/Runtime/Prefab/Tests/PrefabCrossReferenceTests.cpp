#include "PrefabExpandTestScene.h"

#include <Object/PropertyPath.h>
#include <World/LevelExpandedReference.generated.h>

// 중첩 노드로 가는 참조 행(crossReferences) 펼치기 시험이다(Docs/Design/Prefab/
// 12-Pf6NestingVariant.ko.md 15.24절 PF6c2b2): 강한 단일·ObjectRefArray 원소(한 묶음)·weak
// 단일·weak 배열 원소가 중첩 노드·중첩 집합의 추가 Actor·추가 중첩 층 노드를 가리킨다. 지운 대상·
// 없는 필드·참조가 아닌 끝·대상 타입 다름의 진단과 Cooked 실패, 입력 계약, 배열 index 범위를 본다.
using namespace rocks;
using world_fixture::PrefabCacheActor;
using world_fixture::PrefabLinkActor;
using world_fixture::SaveActor;

namespace prefab_cross_reference_tests_file {

using namespace rocks::prefab_expand_test_support;

namespace {

// 참조 행 시험의 배열 자리 길이다(crew·weakList — 저장이 null 자리를 남긴 모양).
constexpr usize LinkSlots = 2;
// 본문 길이를 넘는 배열 index다.
constexpr uint32 PastSlot = 5;

// 행 하나다(target은 중첩 경로와 NodeGuid, 경로는 단계 하나 — indexed면 그 index의 원소).
PrefabCrossReference Row(Allocator& allocator, uint32 referrer, Span<const Guid> path, Guid node,
                         Guid field, bool indexed = false, uint32 index = 0) noexcept {
    PrefabCrossReference row(allocator);
    row.referrer = referrer;
    row.target.node = node;
    LevelExpandedReferenceStep step;
    step.field = field;
    step.indexed = indexed;
    step.index = index;
    if (!row.target.instancePath.TryAppend(path) || !row.path.TryPushBack(step)) {
        CHECK(false);
    }

    return row;
}

// 펼친 link Actor가 담은 참조 값이다(spawn한 target World에서 읽는다).
struct LinkValues {
    ObjectHandle strong;
    ObjectHandle typed;
    ObjectHandle crew[LinkSlots];
    ObjectHandle weak;
    ObjectHandle weakList[LinkSlots];
    usize crewSize = 0;
    usize weakListSize = 0;
};

// 참조 행 장면이다: Inner = alpha(PrefabCacheActor)·beta(SaveActor)·gamma(SaveActor), Outer 본문 =
// link(PrefabLinkActor — crew·weakList에 null 자리 둘).
struct LinkScene {
    explicit LinkScene(uint64 context) noexcept : scene(context) {
    }

    bool
    Ready(ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor) noexcept {
        if (!scene.Ready(configuration)) {
            return false;
        }

        alpha = scene.Author<PrefabCacheActor>();
        beta = scene.Scored(BaseScore);
        gamma = scene.Scored(MiddleScore);
        link = scene.Author<PrefabLinkActor>();
        // ObjectRefArray는 경로 넣기로, weak 배열은 직접 null 자리를 둔다.
        FieldValue empty(scene.allocator);
        empty.kind = ValueKind::ObjectReference;
        for (usize slot = 0; slot < LinkSlots; ++slot) {
            const PathStep steps[] = {
                {FieldOf<PrefabLinkActor>("crew"), static_cast<uint32>(slot), PathSelector::Index}};
            if (!PathInsertElement(scene.source->Objects(), scene.source->Access(), link,
                                   PropertyPath{steps}, &empty)) {
                return false;
            }
        }

        auto listed =
            scene.source->With<PrefabLinkActor>(link, [](PrefabLinkActor& value) noexcept {
                bool made = true;
                for (usize slot = 0; slot < LinkSlots; ++slot) {
                    made = made && value.weakList.TryPushBack(WeakObjectRef<Object>{}).IsOk();
                }

                return made;
            });
        return listed && listed.Value();
    }

    Guid Alpha() noexcept {
        return scene.NodeOf(alpha);
    }

    Guid Beta() noexcept {
        return scene.NodeOf(beta);
    }

    Guid Gamma() noexcept {
        return scene.NodeOf(gamma);
    }

    // Inner 입력이다.
    UniquePtr<PrefabArchetypeInput> Inner() noexcept {
        const ObjectHandle roots[] = {alpha, beta, gamma};
        return scene.PlainInput(roots, InnerAsset);
    }

    // Outer 입력이다(본문 link + Inner 중첩 N, 집합 set, 행 rows).
    UniquePtr<PrefabArchetypeInput> Outer(PrefabOverrideSet&& set,
                                          Array<PrefabCrossReference>&& rows) noexcept {
        const ObjectHandle roots[] = {link};
        auto input = scene.PlainInput(roots, OuterAsset);
        PrefabPlacement placement = scene.Nested(NestedFirst, InnerAsset);
        placement.overrides = Move(set);
        CHECK(input->nested.TryPushBack(Move(placement)));
        input->crossReferences = Move(rows);
        return input;
    }

    Result<void> Resolve(PrefabOverrideSet&& set, Array<PrefabCrossReference>&& rows,
                         PrefabResolveOutput& out, AssetDiagnostic& failure) noexcept {
        InputBuilder builder(scene, OuterAsset);
        builder.Add(Outer(Move(set), Move(rows)));
        builder.Add(Inner());
        return prefab_expand_test_support::Resolve(scene, builder, out, failure,
                                                   scene.configuration);
    }

    LinkValues Read(ObjectHandle spawned) noexcept {
        LinkValues values;
        auto read =
            scene.target->With<PrefabLinkActor>(spawned, [&](PrefabLinkActor& value) noexcept {
                values.strong = value.strong.Handle();
                values.typed = value.typed.Handle();
                values.weak = value.weak.Handle();
                values.crewSize = value.crew.Size();
                values.weakListSize = value.weakList.Size();
                for (usize slot = 0; slot < LinkSlots && slot < value.crew.Size(); ++slot) {
                    values.crew[slot] = value.crew[slot];
                }

                for (usize slot = 0; slot < LinkSlots && slot < value.weakList.Size(); ++slot) {
                    values.weakList[slot] = value.weakList[slot].Handle();
                }
            });
        CHECK(read);
        return values;
    }

    ExpandScene scene;
    ObjectHandle alpha;
    ObjectHandle beta;
    ObjectHandle gamma;
    ObjectHandle link;
};

} // namespace

// 행이 채우는 자리(15.24절): 강한 단일(strong·typed), ObjectRefArray 원소 둘(이웃 행 — 준비 사본
// 하나), weak 단일, weak 배열 원소가 중첩 노드([N]), 중첩 집합의 추가 Actor([N] + 추가 NodeGuid),
// 추가 중첩 층 노드([N, G])를 가리킨다. 펼친 원형을 spawn한 값이 그 노드의 spawn handle이고 행이
// 없는 자리(weakList[0])는 null이다.
TEST(PrefabNesting_CrossReferencesFilled) {
    LinkScene link(41);
    REQUIRE(link.Ready());
    ExpandScene& scene = link.scene;
    const Guid alpha = link.Alpha();
    const Guid beta = link.Beta();

    // 집합: 추가 Actor(SaveActor)와 Inner를 G로 더 둔다.
    SetBuilder set(scene.allocator);
    REQUIRE(set.Add(PrefabAddedNodeKind::Object, 0, GeneratedType<SaveActor>::Id(), Name{},
                    AddedActor, GeneratedType<SaveActor>::Schema().version) != 0);
    REQUIRE(set.AddNested(AddedNestedInner, InnerAsset) != 0);

    const Guid mainPath[] = {NestedFirst};
    const Guid layerPath[] = {NestedFirst, AddedNestedInner};
    const Span<const Guid> prefix(mainPath, 1);
    const Span<const Guid> layer(layerPath, 2);
    Array<PrefabCrossReference> rows(scene.allocator);
    REQUIRE(rows.TryPushBack(
        Row(scene.allocator, 0, prefix, beta, FieldOf<PrefabLinkActor>("strong"))));
    REQUIRE(rows.TryPushBack(
        Row(scene.allocator, 0, prefix, alpha, FieldOf<PrefabLinkActor>("typed"))));
    REQUIRE(rows.TryPushBack(
        Row(scene.allocator, 0, prefix, AddedActor, FieldOf<PrefabLinkActor>("crew"), true, 0)));
    REQUIRE(rows.TryPushBack(
        Row(scene.allocator, 0, layer, alpha, FieldOf<PrefabLinkActor>("crew"), true, 1)));
    REQUIRE(
        rows.TryPushBack(Row(scene.allocator, 0, layer, beta, FieldOf<PrefabLinkActor>("weak"))));
    REQUIRE(rows.TryPushBack(
        Row(scene.allocator, 0, prefix, alpha, FieldOf<PrefabLinkActor>("weakList"), true, 1)));

    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(link.Resolve(Move(set.set), Move(rows), out, failure));
    const PrefabArchetype& root = *out.root;
    // link → [N] alpha·beta·gamma → [N, G] alpha·beta·gamma → 추가 Actor.
    REQUIRE(root.NodeCount() == 8);
    CHECK(root.ResolveIssues().IsEmpty());
    auto self = root.FindNode(scene.NodeOf(link.link));
    auto mainAlpha = root.FindNode(prefix, alpha);
    auto mainBeta = root.FindNode(prefix, beta);
    auto added = root.FindNode(prefix, AddedActor);
    auto layerAlpha = root.FindNode(layer, alpha);
    auto layerBeta = root.FindNode(layer, beta);
    REQUIRE(self && mainAlpha && mainBeta && added && layerAlpha && layerBeta);
    CHECK(self.Value() == 0);

    ObjectHandle spawned[8];
    auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 8));
    REQUIRE(made);
    const LinkValues values = link.Read(spawned[0]);
    CHECK(values.strong == spawned[mainBeta.Value()]);
    CHECK(values.typed == spawned[mainAlpha.Value()]);
    REQUIRE(values.crewSize == LinkSlots);
    CHECK(values.crew[0] == spawned[added.Value()]);
    CHECK(values.crew[1] == spawned[layerAlpha.Value()]);
    CHECK(values.weak == spawned[layerBeta.Value()]);
    REQUIRE(values.weakListSize == LinkSlots);
    CHECK(values.weakList[0].IsNull());
    CHECK(values.weakList[1] == spawned[mainAlpha.Value()]);
}

// 행 진단(15.24절): 지운 대상은 null과 {PrefabReferenceToRemovedNode, CrossReference, 행 번호},
// 대상 타입이 다르거나(typed → SaveActor) 끝이 참조가 아니면(plain) PrefabOverrideTypeMismatch,
// 없는 필드는 PrefabOverrideOrphaned다. 진단 node는 referrer, path는 본문 경로 0이고 진단 뒤의
// 행도 쓴다. Cooked는 고아·타입 진단을 실패로 바꾸고(failure.code) 지운 대상은 진단만이다.
TEST(PrefabNesting_CrossReferenceIssues) {
    auto buildRows = [](LinkScene& link, bool removedOnly) noexcept {
        Allocator& allocator = link.scene.allocator;
        const Guid mainPath[] = {NestedFirst};
        const Span<const Guid> prefix(mainPath, 1);
        Array<PrefabCrossReference> rows(allocator);
        CHECK(rows.TryPushBack(
            Row(allocator, 0, prefix, link.Beta(), FieldOf<PrefabLinkActor>("strong"))));
        if (!removedOnly) {
            CHECK(rows.TryPushBack(
                Row(allocator, 0, prefix, link.Gamma(), FieldOf<PrefabLinkActor>("typed"))));
            CHECK(rows.TryPushBack(
                Row(allocator, 0, prefix, link.Alpha(), FieldOf<PrefabLinkActor>("plain"))));
            CHECK(rows.TryPushBack(
                Row(allocator, 0, prefix, link.Alpha(), FieldOf<SaveActor>("score"))));
        }

        CHECK(rows.TryPushBack(
            Row(allocator, 0, prefix, link.Alpha(), FieldOf<PrefabLinkActor>("weak"))));
        return rows;
    };
    // 집합: beta를 지운다.
    auto removal = [](LinkScene& link) noexcept {
        SetBuilder set(link.scene.allocator);
        CHECK(set.set.removed.TryPushBack(set.Archetype(link.Beta())));
        return Move(set.set);
    };

    {
        LinkScene link(42);
        REQUIRE(link.Ready());
        ExpandScene& scene = link.scene;
        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        REQUIRE(link.Resolve(removal(link), buildRows(link, false), out, failure));
        const PrefabArchetype& root = *out.root;
        REQUIRE(root.NodeCount() == 3);
        const Span<const PrefabArchetypeIssue> issues = root.ResolveIssues();
        CHECK(issues.Size() == 4);
        const Guid referrer = scene.NodeOf(link.link);
        const AssetDiagnosticCode codes[] = {AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                                             AssetDiagnosticCode::PrefabOverrideTypeMismatch,
                                             AssetDiagnosticCode::PrefabOverrideTypeMismatch,
                                             AssetDiagnosticCode::PrefabOverrideOrphaned};
        for (uint32 row = 0; row < 4; ++row) {
            CHECK(HasResolveIssue(issues, OuterAsset, codes[row],
                                  PrefabOverrideEntryKind::CrossReference, row, 0));
        }

        for (const PrefabArchetypeIssue& issue : issues) {
            CHECK(issue.issue.node == referrer);
        }

        ObjectHandle spawned[3];
        auto made = scene.Spawn(out.root, Span<ObjectHandle>(spawned, 3));
        REQUIRE(made);
        const Guid mainPath[] = {NestedFirst};
        auto alpha = root.FindNode(Span<const Guid>(mainPath, 1), link.Alpha());
        REQUIRE(alpha);
        const LinkValues values = link.Read(spawned[0]);
        CHECK(values.strong.IsNull());
        CHECK(values.typed.IsNull());
        CHECK(values.weak == spawned[alpha.Value()]);
    }

    {
        // Cooked: 타입 진단이 실패다(분류 단계의 행 2가 쓰기 단계의 행 1보다 먼저 난다).
        LinkScene link(43);
        REQUIRE(link.Ready(ClassDefaultsConfiguration::Cooked));
        PrefabResolveOutput out(link.scene.allocator);
        AssetDiagnostic failure;
        auto made = link.Resolve(removal(link), buildRows(link, false), out, failure);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::PrefabOverrideTypeMismatch);
        CHECK(failure.asset == OuterAsset);
        CHECK(out.root.Get() == nullptr);
    }

    {
        // Cooked: 지운 대상은 진단만이고 성공한다. 없는 필드는 고아 실패다.
        LinkScene link(44);
        REQUIRE(link.Ready(ClassDefaultsConfiguration::Cooked));
        PrefabResolveOutput out(link.scene.allocator);
        AssetDiagnostic failure;
        REQUIRE(link.Resolve(removal(link), buildRows(link, true), out, failure));
        CHECK(HasResolveIssue(out.root->ResolveIssues(), OuterAsset,
                              AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                              PrefabOverrideEntryKind::CrossReference, 0, 0));

        const Guid mainPath[] = {NestedFirst};
        Array<PrefabCrossReference> orphan(link.scene.allocator);
        REQUIRE(orphan.TryPushBack(Row(link.scene.allocator, 0, Span<const Guid>(mainPath, 1),
                                       link.Alpha(), FieldOf<SaveActor>("score"))));
        PrefabResolveOutput rejected(link.scene.allocator);
        AssetDiagnostic orphanFailure;
        auto made = link.Resolve(PrefabOverrideSet(link.scene.allocator), Move(orphan), rejected,
                                 orphanFailure);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
        CHECK(orphanFailure.code == AssetDiagnosticCode::PrefabOverrideOrphaned);
    }
}

// 행 입력 계약(15.24절)은 InvalidArgument다: 본문 없음, referrer 범위, 경로 단계 0개, 정규형이 아닌
// 단계, 대상 경로 0개, variant 입력의 행. 배열 index가 본문 길이를 넘으면 CorruptData다.
TEST(PrefabNesting_CrossReferenceContract) {
    LinkScene link(45);
    REQUIRE(link.Ready());
    ExpandScene& scene = link.scene;
    Allocator& allocator = scene.allocator;
    const Guid mainPath[] = {NestedFirst};
    const Span<const Guid> prefix(mainPath, 1);
    const Guid crew = FieldOf<PrefabLinkActor>("crew");
    const Guid strong = FieldOf<PrefabLinkActor>("strong");

    auto expectFailure = [&](PrefabCrossReference&& row, ErrorCode expected) noexcept {
        Array<PrefabCrossReference> rows(allocator);
        CHECK(rows.TryPushBack(Move(row)));
        PrefabResolveOutput out(allocator);
        AssetDiagnostic failure;
        auto made = link.Resolve(PrefabOverrideSet(allocator), Move(rows), out, failure);
        CHECK(!made && made.Error() == expected);
        CHECK(failure.asset == OuterAsset);
        CHECK(out.root.Get() == nullptr);
    };

    // referrer가 본문 밖이다(본문 노드는 link 하나).
    expectFailure(Row(allocator, 1, prefix, link.Alpha(), strong), ErrorCode::InvalidArgument);
    {
        PrefabCrossReference row = Row(allocator, 0, prefix, link.Alpha(), strong);
        row.path.Clear();
        expectFailure(Move(row), ErrorCode::InvalidArgument);
    }

    // indexed가 아닌데 index가 있다.
    expectFailure(Row(allocator, 0, prefix, link.Alpha(), strong, false, 1),
                  ErrorCode::InvalidArgument);
    expectFailure(Row(allocator, 0, {}, link.Alpha(), strong), ErrorCode::InvalidArgument);
    expectFailure(Row(allocator, 0, prefix, link.Alpha(), crew, true, PastSlot),
                  ErrorCode::CorruptData);

    {
        // 본문 없는 입력의 행이다.
        auto outer = scene.Composite(OuterAsset, 5);
        REQUIRE(outer->nested.TryPushBack(scene.Nested(NestedFirst, InnerAsset)));
        REQUIRE(
            outer->crossReferences.TryPushBack(Row(allocator, 0, prefix, link.Alpha(), strong)));
        InputBuilder builder(scene, OuterAsset);
        builder.Add(Move(outer));
        builder.Add(link.Inner());
        PrefabResolveOutput out(allocator);
        AssetDiagnostic failure;
        auto made = Resolve(scene, builder, out, failure);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
    }

    {
        // variant 입력의 행이다.
        auto variant = scene.Composite(AssetB, 2);
        variant->base = InnerAsset;
        REQUIRE(
            variant->crossReferences.TryPushBack(Row(allocator, 0, prefix, link.Alpha(), strong)));
        InputBuilder builder(scene, AssetB);
        builder.Add(Move(variant));
        builder.Add(link.Inner());
        PrefabResolveOutput out(allocator);
        AssetDiagnostic failure;
        auto made = Resolve(scene, builder, out, failure);
        CHECK(!made && made.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.asset == AssetB);
    }
}

} // namespace prefab_cross_reference_tests_file
