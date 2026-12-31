#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Prefab/PrefabOverride.generated.h>
#include <PrefabEditor/PrefabApply.h>
#include <PrefabEditor/PrefabApplyPlan.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include "PrefabLayeredTestScene.h"

// Apply 안쪽 목표 끝 시험이다(Docs/Design/Prefab/20-Pf7c3Inner.ko.md 16.29.13절 PF7c3b): 인스턴스
// I의 고른 항목을 I가 쓰는 안쪽 prefab T에 올리면 T와, T에서 뿌리 P까지 길에서 그 값을 덮던 사이
// 층이 안쪽부터 저장되고 원 World가 한 번 전파된다. 결과 원형은 원 World 인스턴스(I2·따로 놓은 T
// 인스턴스)로 다시 해석해 본다.
namespace rocks::prefab_placement_test::apply_inner_file {

using namespace layered_test;
using world_fixture::PrefabOverrideActor;

namespace {

using Kind = PrefabOverrideEntryKind;

// 사이 층이 덮던 score, Link 중첩 층 score, I에서 고친 score, variant V score다.
constexpr int32 MidScore = 13;
constexpr int32 LinkScore = 19;
constexpr int32 EditedScore = 23;
constexpr int32 VariantScore = 41;
// Probe point 값과 marker다(빼기 실패 시험).
constexpr int32 PointX = 3;
constexpr int32 PointY = 5;
constexpr uint32 InnerMarker = 7;
// Probe scores key다(key 항목 빼기 시험).
constexpr uint32 ProbeKey = 4;
// variant V가 더한 추가 중첩 G1의 NodeGuid다.
constexpr Guid VariantNestedNode{0x494e4e52ull, 6};
// P의 둘째 Pair 중첩 [N2], Link의 Pair 중첩 [M1], 따로 놓은 Pair·Duo 인스턴스다.
constexpr Guid SecondNested{0x494e4e52ull, 1};
constexpr Guid MidNested{0x494e4e52ull, 2};
constexpr Guid LoosePair{0x494e4e52ull, 3};
constexpr Guid LooseDuo{0x494e4e52ull, 4};
// P 저장 때 [N1] holder에 더한 SaveComponent(O_1 추가 노드)의 NodeGuid다.
constexpr Guid MidPartNode{0x494e4e52ull, 5};
// PrefabOverrideActor 하나를 본문으로 가진 prefab이다(빼기 실패 시험의 중첩).
constexpr uint64 ProbeId = 5747;
constexpr const char* ProbePath = "/Game/Prefabs/Probe";
// 적용 전용 World salt다.
constexpr uint64 ScratchSalt = 3;
// 따로 놓은 인스턴스 y다.
constexpr double LooseY = 400.0;

// P 저장 때 [N1] 사이 층에 둘 것이다.
enum class MidEdit {
    // [N1] holder score.
    HolderScore,
    // [N1]·[N2] target score.
    TargetScore,
    // [N1] holder score와 holder 아래 SaveComponent(MidPartNode).
    HolderScoreAndPart
};

// 원 World sync fill이다: I 추적 항목에 더한 최상위 Actor와 명시 표지를 준다.
struct InnerFill {
    Guid instanceGuid;
    ObjectHandle roots[1];
    usize rootCount = 0;
    const PrefabExplicitOverrides* marks = nullptr;

    static Result<void> Fill(PrefabInstanceId, const PrefabInstanceRecord& record,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        const auto* self = static_cast<const InnerFill*>(user);
        if (record.instanceGuid == self->instanceGuid) {
            input.addedRoots = Span<const ObjectHandle>(self->roots, self->rootCount);
            input.explicitOverrides = self->marks;
        }

        return Result<void>::Success();
    }
};

// 추적 인스턴스 id의 Actor와 roots를 파괴하고 Settle한다.
bool InnerDestroy(World& world, PrefabWorld& prefabs, PrefabInstanceId id,
                  Span<const ObjectHandle> roots = {}) noexcept {
    Array<ObjectHandle> actors(prefabs.GetAllocator());
    const PrefabInstanceRecord* record = id.IsValid() ? prefabs.FindInstance(id) : nullptr;
    if (record != nullptr && !actors.TryAppend(record->actors.View())) {
        return false;
    }

    if (!actors.TryAppend(roots)) {
        return false;
    }

    for (const ObjectHandle actor : actors) {
        if (!world.DestroyActor(actor)) {
            return false;
        }
    }

    return world.Settle().IsOk();
}

// 전파 결과에서 old의 원소다(없으면 null).
const PrefabRebaseResult* InnerElement(const PrefabApplyResult& result,
                                       PrefabInstanceId old) noexcept {
    for (const PrefabRebaseResult& rebased : result.rebased) {
        if (rebased.old == old) {
            return &rebased;
        }
    }

    return nullptr;
}

// 전파 결과에서 old의 지금 id다(없으면 old).
PrefabInstanceId InnerCurrent(const PrefabApplyResult& result, PrefabInstanceId old) noexcept {
    const PrefabRebaseResult* found = InnerElement(result, old);
    return found != nullptr ? found->current : old;
}

bool InnerHasIssue(Span<const PrefabOverrideIssue> issues, AssetDiagnosticCode code) noexcept {
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == code) {
            return true;
        }
    }

    return false;
}

bool InnerSamePath(Span<const Guid> left, Span<const Guid> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

// targets에서 (asset, 접두)인 목표 번호다(없으면 targets 수).
uint32 InnerTargetOf(const PrefabApplyPlan& plan, uint64 asset, Span<const Guid> prefix) noexcept {
    for (usize index = 0; index < plan.targets.Size(); ++index) {
        const PrefabApplyTarget& target = plan.targets[index];
        if (target.asset == FixedId(asset) && InnerSamePath(target.prefix.View(), prefix)) {
            return static_cast<uint32>(index);
        }
    }

    return static_cast<uint32>(plan.targets.Size());
}

// prefab 저장물의 instanceGuid 중첩 배치다(없으면 null).
const PrefabPlacement* InnerNestedOf(const PrefabAsset* asset, const Guid& instance) noexcept {
    if (asset == nullptr) {
        return nullptr;
    }

    for (const PrefabPlacement& nested : asset->nested) {
        if (nested.instanceGuid == instance) {
            return &nested;
        }
    }

    return nullptr;
}

usize InnerNestedCount(const PrefabOverrideSet& set) noexcept {
    usize count = 0;
    for (const PrefabAddedNode& node : set.added) {
        count += node.kind == PrefabAddedNodeKind::NestedInstance ? 1 : 0;
    }

    return count;
}

bool InnerSetPoint(World& world, ObjectHandle actor, int32 x, int32 y) noexcept {
    return world
        .With<PrefabOverrideActor>(actor,
                                   [&](PrefabOverrideActor& value) noexcept {
                                       if (x != 0) {
                                           value.point.x = x;
                                       }

                                       if (y != 0) {
                                           value.point.y = y;
                                       }
                                   })
        .IsOk();
}

// Apply 안쪽 목표 장면이다: 원 World에서 prefab 나무를 저장하고 저작 인스턴스를 치운 뒤 I
// (SecondInstance)·I2(ThirdInstance)와 따로 놓은 Pair·Duo 인스턴스를 둔다. 적용 World는 따로 연다.
struct InnerScene {
    explicit InnerScene(const char* name) noexcept : save(name), scratch(save.scene) {
    }

    bool Start() noexcept {
        if (!save.ready || !AuthorPairAndDuo(save, nodes)) {
            return false;
        }

        archetypes = MakePrefabPlacementArchetypes(save.side.source);
        return true;
    }

    // P(Outer) = keeper + [N1](와 second면 [N2]) Pair 중첩이고 edit대로 사이 층을 둔다.
    bool BuildPairNested(MidEdit edit, bool second = false, bool layered = false) noexcept {
        if (!Start()) {
            return false;
        }

        World& world = *save.side.world;
        PrefabWorld& prefabs = *save.side.prefabs;
        auto first = save.Place(FirstInstance, PairId, At(FirstX, 0.0, 0.0));
        if (!first) {
            return false;
        }

        PrefabInstanceId ids[2] = {first.Value(), PrefabInstanceId{}};
        usize count = 1;
        if (second) {
            auto other = save.Place(SecondNested, PairId, At(-FirstX, 0.0, 0.0));
            if (!other) {
                return false;
            }

            ids[count++] = other.Value();
        }

        GuidFill part{};
        if (edit == MidEdit::TargetScore) {
            for (usize index = 0; index < count; ++index) {
                auto target = FindPrefabNode(prefabs, ids[index], nodes.target);
                if (!target || !SetScore(world, target.Value(), MidScore)) {
                    return false;
                }
            }
        } else {
            auto holder = FindPrefabNode(prefabs, first.Value(), nodes.holder);
            if (!holder || !SetScore(world, holder.Value(), MidScore)) {
                return false;
            }

            if (edit == MidEdit::HolderScoreAndPart) {
                auto added = world.AddComponent<SaveComponent>(holder.Value());
                if (!added) {
                    return false;
                }

                part = GuidFill{first.Value(), added.Value(), MidPartNode};
            }
        }

        const ObjectHandle keeperActor = save.Spawn<SaveActor>();
        if (keeperActor.IsNull()) {
            return false;
        }

        const ObjectHandle roots[] = {keeperActor};
        PrefabSaveInput input = save.Input(Span<const PrefabInstanceId>(ids, count), roots);
        if (edit == MidEdit::HolderScoreAndPart) {
            input.inputs = part.Inputs();
        }

        if (!save.Save(input)) {
            return false;
        }

        keeper = EntityOf(world, keeperActor);
        for (usize index = 0; index < count; ++index) {
            if (!InnerDestroy(world, prefabs, ids[index])) {
                return false;
            }
        }

        return InnerDestroy(world, prefabs, PrefabInstanceId{}, roots) && Finish(OuterId, layered);
    }

    // Link = anchor + [M1] Pair(holder LinkScore), P(Outer) = keeper + [N1] Link([M1] holder
    // MidScore)다.
    bool BuildTwoLevels() noexcept {
        if (!Start() || !save.NewPrefab(LinkId, LinkPath)) {
            return false;
        }

        World& world = *save.side.world;
        PrefabWorld& prefabs = *save.side.prefabs;
        auto inner = save.Place(MidNested, PairId, At(FirstX, 0.0, 0.0));
        const ObjectHandle anchorActor = save.Spawn<SaveActor>();
        if (!inner || anchorActor.IsNull()) {
            return false;
        }

        auto innerHolder = FindPrefabNode(prefabs, inner.Value(), nodes.holder);
        if (!innerHolder || !SetScore(world, innerHolder.Value(), LinkScore)) {
            return false;
        }

        const PrefabInstanceId innerIds[] = {inner.Value()};
        const ObjectHandle linkRoots[] = {anchorActor};
        if (!save.Save(save.Input(innerIds, linkRoots), LinkId)) {
            return false;
        }

        anchor = EntityOf(world, anchorActor);
        if (!InnerDestroy(world, prefabs, inner.Value(), linkRoots)) {
            return false;
        }

        auto nested = save.Place(FirstInstance, LinkId, At(FirstX, 0.0, 0.0));
        const ObjectHandle keeperActor = save.Spawn<SaveActor>();
        if (!nested || keeperActor.IsNull()) {
            return false;
        }

        const Guid midPath[] = {MidNested};
        auto midHolder =
            FindPrefabNode(prefabs, nested.Value(), Span<const Guid>(midPath), nodes.holder);
        if (!midHolder || !SetScore(world, midHolder.Value(), MidScore)) {
            return false;
        }

        const PrefabInstanceId ids[] = {nested.Value()};
        const ObjectHandle roots[] = {keeperActor};
        if (!save.Save(save.Input(ids, roots))) {
            return false;
        }

        keeper = EntityOf(world, keeperActor);
        return InnerDestroy(world, prefabs, nested.Value(), roots) && Finish(OuterId, false);
    }

    // Pair의 variant(VariantId)를 저장하고 저작 인스턴스를 치운다. addedNested면 V가 Duo를 G1로
    // 더하고 G1 extra score를, 아니면 holder score를 VariantScore로 둔다.
    bool AuthorVariant(bool addedNested) noexcept {
        if (!save.NewPrefab(VariantId, VariantPath)) {
            return false;
        }

        World& world = *save.side.world;
        PrefabWorld& prefabs = *save.side.prefabs;
        PrefabOverrideSet authoring(save.scene.env.allocator);
        if (addedNested) {
            AddNestedNode(authoring, VariantNestedNode, DuoId, Transform{});
        }

        auto edit = save.Place(PrefabVariantEditGuid(FixedId(VariantId)), PairId, Transform{},
                               addedNested ? &authoring : nullptr);
        if (!edit) {
            return false;
        }

        auto scored = addedNested
                          ? LayerNodeOf(prefabs, edit.Value(), nodes.extra, VariantNestedNode)
                          : FindPrefabNode(prefabs, edit.Value(), nodes.holder);
        return scored && SetScore(world, scored.Value(), VariantScore) &&
               save.Save(VariantInput(save, edit.Value()), VariantId) &&
               InnerDestroy(world, prefabs, edit.Value());
    }

    // P = Pair의 variant(V: holder VariantScore, addedNested면 G1 extra VariantScore)다.
    bool BuildVariant(bool layered = false, bool addedNested = false) noexcept {
        if (!Start() || !AuthorVariant(addedNested)) {
            return false;
        }

        variant = true;
        return Finish(VariantId, layered);
    }

    // P(Outer) = keeper + [N1] Variant(V: holder VariantScore)이고 O_1이 holder score MidScore다.
    bool BuildNestedVariant() noexcept {
        if (!Start() || !AuthorVariant(false)) {
            return false;
        }

        World& world = *save.side.world;
        PrefabWorld& prefabs = *save.side.prefabs;
        auto nested = save.Place(FirstInstance, VariantId, At(FirstX, 0.0, 0.0));
        const ObjectHandle keeperActor = save.Spawn<SaveActor>();
        if (!nested || keeperActor.IsNull()) {
            return false;
        }

        auto holder = FindPrefabNode(prefabs, nested.Value(), nodes.holder);
        if (!holder || !SetScore(world, holder.Value(), MidScore)) {
            return false;
        }

        const PrefabInstanceId ids[] = {nested.Value()};
        const ObjectHandle roots[] = {keeperActor};
        if (!save.Save(save.Input(ids, roots))) {
            return false;
        }

        keeper = EntityOf(world, keeperActor);
        return InnerDestroy(world, prefabs, nested.Value(), roots) && Finish(OuterId, false);
    }

    // Probe = PrefabOverrideActor 하나, P(Outer) = keeper + [N1] Probe다. O_1은 keyed면
    // scores[ProbeKey] = MidScore(key 항목), 아니면 point.y = PointY(값 항목)다.
    bool BuildProbe(bool keyed = false) noexcept {
        if (!Start() || !save.NewPrefab(ProbeId, ProbePath)) {
            return false;
        }

        World& world = *save.side.world;
        PrefabWorld& prefabs = *save.side.prefabs;
        const ObjectHandle probeActor = save.Spawn<PrefabOverrideActor>();
        if (probeActor.IsNull()) {
            return false;
        }

        const ObjectHandle probeRoots[] = {probeActor};
        if (!save.Save(MakePrefabBodySaveInput(probeRoots), ProbeId)) {
            return false;
        }

        probe = EntityOf(world, probeActor);
        if (!InnerDestroy(world, prefabs, PrefabInstanceId{}, probeRoots)) {
            return false;
        }

        auto nested = save.Place(FirstInstance, ProbeId, At(FirstX, 0.0, 0.0));
        const ObjectHandle keeperActor = save.Spawn<SaveActor>();
        if (!nested || keeperActor.IsNull()) {
            return false;
        }

        auto nestedProbe = FindPrefabNode(prefabs, nested.Value(), probe);
        if (!nestedProbe) {
            return false;
        }

        if (keyed) {
            auto set = world.With<PrefabOverrideActor>(
                nestedProbe.Value(), [](PrefabOverrideActor& value) noexcept {
                    return value.scores.InsertOrAssign(ProbeKey, MidScore).IsOk();
                });
            if (!set || !set.Value()) {
                return false;
            }
        } else if (!InnerSetPoint(world, nestedProbe.Value(), 0, PointY)) {
            return false;
        }

        const PrefabInstanceId ids[] = {nested.Value()};
        const ObjectHandle roots[] = {keeperActor};
        if (!save.Save(save.Input(ids, roots))) {
            return false;
        }

        keeper = EntityOf(world, keeperActor);
        return InnerDestroy(world, prefabs, nested.Value(), roots) && Finish(OuterId, false);
    }

    // sync를 InnerFill로 다시 두고 I·I2·따로 놓은 Pair·Duo를 놓은 뒤 적용 World를 연다.
    bool Finish(uint64 asset, bool layered) noexcept {
        save.side.sync.Reset();
        fill.instanceGuid = SecondInstance;
        fill.marks = &marks;
        auto synced = PrefabPlacementSync::Create(save.scene.env.allocator, *save.side.placements,
                                                  PrefabPlacementInputs{&InnerFill::Fill, &fill});
        if (!synced) {
            return false;
        }

        save.side.sync = Move(synced.Value());
        auto placed = layered ? PlaceLayered(save, SecondInstance, asset, At(0.0, SecondY, 0.0))
                              : save.Place(SecondInstance, asset, At(0.0, SecondY, 0.0));
        auto other = save.Place(ThirdInstance, asset, At(0.0, -SecondY, 0.0));
        auto pair = save.Place(LoosePair, PairId, At(0.0, LooseY, 0.0));
        auto duo = save.Place(LooseDuo, DuoId, At(0.0, -LooseY, 0.0));
        if (!placed || !other || !pair || !duo) {
            return false;
        }

        instance = placed.Value();
        second = other.Value();
        loosePair = pair.Value();
        looseDuo = duo.Value();
        return scratch.Start(ScratchSalt) && scratch.Open().IsOk();
    }

    ObjectHandle Node(PrefabInstanceId id, Span<const Guid> path, const Guid& node) noexcept {
        auto found = FindPrefabNode(*save.side.prefabs, id, path, node);
        CHECK(found);
        return found ? found.Value() : ObjectHandle{};
    }

    // (asset, prefix) 목표 기준 plan을 prepare·base·out에 만든다.
    bool PlanInto(uint64 asset, Span<const Guid> prefix, PrefabApplyPlanInput& prepareOut,
                  PrefabApplyPlan& baseOut, PrefabApplyPlan& out) noexcept {
        if (!save.side.world->Settle()) {
            return false;
        }

        const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(instance);
        if (record == nullptr) {
            return false;
        }

        prepareOut = PrefabApplyPlanInput{};
        prepareOut.variant = variant;
        prepareOut.archetypes = &archetypes;
        if (!save.side.sync->FillCaptureInput(instance, *record, prepareOut.capture) ||
            !PlanPrefabApply(*save.side.prefabs, instance, prepareOut, baseOut, &planIssues)) {
            return false;
        }

        prepareOut.target = InnerTargetOf(baseOut, asset, prefix);
        if (prepareOut.target >= baseOut.targets.Size()) {
            return false;
        }

        return PlanPrefabApply(*save.side.prefabs, instance, prepareOut, out, &planIssues).IsOk();
    }

    bool Plan(uint64 asset, Span<const Guid> prefix) noexcept {
        return PlanInto(asset, prefix, prepare, base, plan);
    }

    PrefabApplyInput Input(Span<const PrefabOverrideEntryRef> selection = {}) noexcept {
        PrefabApplyInput input;
        input.source = save.side.placements.Get();
        input.sync = save.side.sync.Get();
        input.instance = instance;
        input.prepare = &prepare;
        input.plan = &plan;
        input.selection = selection;
        input.scratch = scratch.placements.Get();
        input.scratchLevel = scratch.level;
        input.set = save.scene.set.Get();
        input.lock = &save.scene.lock;
        input.explicitOverrides = &marks;
        input.rebase.issues = true;
        input.rebase.before = true;
        return input;
    }

    // (asset, prefix) 목표로 모으고 올린다(selection이 비면 Applicable 전부).
    Result<void> Apply(PrefabApplyResult& result, uint64 asset, Span<const Guid> prefix,
                       AssetDiagnostic* failure = nullptr) noexcept {
        if (!Plan(asset, prefix)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return ApplyPrefabInstance(save.scene.env.allocator, Input(), result, failure);
    }

    // id의 다음 수집 집합이다(sync fill 입력).
    bool Capture(PrefabInstanceId id, PrefabPlacement& out) noexcept {
        const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(id);
        PrefabPlacementCaptureInput input;
        return record != nullptr && save.side.sync->FillCaptureInput(id, *record, input) &&
               CapturePrefabPlacement(*save.side.prefabs, id, input, out);
    }

    // node score 단위의 명시 표지를 둔다.
    bool MarkScore(Span<const Guid> path, const Guid& node) noexcept {
        auto lease = save.scene.env.types.Acquire(GeneratedType<SaveActor>::Id());
        const PathStep scorePath[] = {{FieldOf<SaveActor>("score"), 0, PathSelector::None}};
        return lease && marks.Add(PrefabNodeRef(path, node), lease.Value(), scorePath).IsOk();
    }

    // node score 단위의 명시 표지가 남았는지다.
    bool MarkedScore(Span<const Guid> path, const Guid& node) noexcept {
        const Guid unit[] = {FieldOf<SaveActor>("score")};
        const OverrideSet* units = marks.Units(PrefabNodeRef(path, node));
        return units != nullptr && units->Contains(Span<const Guid>(unit));
    }

    SaveScene save;
    EditorSide scratch;
    Authored nodes;
    PrefabPlacementArchetypes archetypes;
    Guid keeper;
    Guid anchor;
    Guid probe;
    bool variant = false;
    PrefabInstanceId instance;
    PrefabInstanceId second;
    PrefabInstanceId loosePair;
    PrefabInstanceId looseDuo;
    InnerFill fill{};
    PrefabExplicitOverrides marks{save.scene.env.allocator};
    PrefabApplyPlanInput prepare;
    PrefabApplyPlan base{save.scene.env.allocator};
    PrefabApplyPlan plan{save.scene.env.allocator};
    Array<PrefabOverrideIssue> planIssues{save.scene.env.allocator};
};

// 저장 결과 하나를 본다.
void CheckInnerSave(const PrefabApplyResult& result, usize index, uint64 asset) noexcept {
    REQUIRE(index < result.saves.Size());
    const PrefabApplySave& save = result.saves[index];
    CHECK(save.asset == FixedId(asset));
    CHECK(save.saved);
    CHECK(save.written);
    CHECK(save.error == ErrorCode::None);
    CHECK(save.previousRevision != ContentHash{});
}

} // namespace

// [N1] holder score를 N(Pair)에 올리면 Pair 값이 되고 P의 O_1에서 빠진다. 저장은 Pair → P 순이고,
// I 다음 수집은 비며(표지도 지워짐), I2와 따로 놓은 Pair 인스턴스도 새 값을 본다.
TEST(PrefabApply_InnerTargetClearsIntermediate) {
    InnerScene scene("prefab-apply-inner-clears");
    REQUIRE(scene.BuildPairNested(MidEdit::HolderScore));
    World& world = *scene.save.side.world;
    const Guid n1[] = {FirstInstance};
    const ObjectHandle holder = scene.Node(scene.instance, n1, scene.nodes.holder);
    REQUIRE(ScoreOf(world, holder) == MidScore);
    REQUIRE(SetScore(world, holder, EditedScore));
    REQUIRE(scene.MarkScore(n1, scene.nodes.holder));
    const Snapshot pairBefore = scene.save.Take(PairId);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, PairId, n1));
    CHECK(scene.plan.target != 0);
    REQUIRE(result.saves.Size() == 2);
    CheckInnerSave(result, 0, PairId);
    CheckInnerSave(result, 1, OuterId);
    CHECK(result.saves[0].previousRevision == pairBefore.revision);
    CHECK(result.saved);
    CHECK(result.written);

    const PrefabPlacement* nested = InnerNestedOf(scene.save.Asset(OuterId), FirstInstance);
    REQUIRE(nested != nullptr);
    CHECK(nested->overrides.values.IsEmpty());
    const PrefabRebaseResult* own = InnerElement(result, scene.instance);
    REQUIRE(own != nullptr);
    CHECK(own->rebased);
    CHECK(!scene.MarkedScore(n1, scene.nodes.holder));
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.values.IsEmpty());
    CHECK(ScoreOf(world, scene.Node(result.current, n1, scene.nodes.holder)) == EditedScore);
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.second), n1, scene.nodes.holder)) ==
          EditedScore);
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.loosePair), {},
                                    scene.nodes.holder)) == EditedScore);
}

// variant P의 V가 덮던 holder score를 기준 Q(Pair)에 올리면 V에서 빠진다.
TEST(PrefabApply_InnerTargetVariantBase) {
    InnerScene scene("prefab-apply-inner-variant-base");
    REQUIRE(scene.BuildVariant());
    World& world = *scene.save.side.world;
    const ObjectHandle holder = scene.Node(scene.instance, {}, scene.nodes.holder);
    REQUIRE(ScoreOf(world, holder) == VariantScore);
    REQUIRE(SetScore(world, holder, EditedScore));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, PairId, {}));
    REQUIRE(scene.plan.target < scene.plan.targets.Size());
    CHECK(scene.plan.targets[scene.plan.target].step == PrefabApplyTargetStep::Base);
    REQUIRE(result.saves.Size() == 2);
    CheckInnerSave(result, 0, PairId);
    CheckInnerSave(result, 1, VariantId);
    const PrefabAsset* variant = scene.save.Asset(VariantId);
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.values.IsEmpty());
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.second), {}, scene.nodes.holder)) ==
          EditedScore);
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.loosePair), {},
                                    scene.nodes.holder)) == EditedScore);
}

// P → [N1] Link → [M1] Pair에서 Pair에 올리면 P의 O_{N1}과 Link의 nested[M1]이 모두 빠진다(저장은
// Pair → Link → P).
TEST(PrefabApply_InnerTargetTwoLevels) {
    InnerScene scene("prefab-apply-inner-two-levels");
    REQUIRE(scene.BuildTwoLevels());
    World& world = *scene.save.side.world;
    const Guid path[] = {FirstInstance, MidNested};
    const ObjectHandle holder = scene.Node(scene.instance, path, scene.nodes.holder);
    REQUIRE(ScoreOf(world, holder) == MidScore);
    REQUIRE(SetScore(world, holder, EditedScore));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, PairId, path));
    REQUIRE(result.saves.Size() == 3);
    CheckInnerSave(result, 0, PairId);
    CheckInnerSave(result, 1, LinkId);
    CheckInnerSave(result, 2, OuterId);
    const PrefabPlacement* link = InnerNestedOf(scene.save.Asset(LinkId), MidNested);
    const PrefabPlacement* outer = InnerNestedOf(scene.save.Asset(OuterId), FirstInstance);
    REQUIRE(link != nullptr);
    REQUIRE(outer != nullptr);
    CHECK(link->overrides.values.IsEmpty());
    CHECK(outer->overrides.values.IsEmpty());
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.second), path,
                                    scene.nodes.holder)) == EditedScore);
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.loosePair), {},
                                    scene.nodes.holder)) == EditedScore);
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.values.IsEmpty());
}

// 부분 성공: 적용 World에 P 편집 세션이 있어 사이 층 P 열기가 막히면 Pair 저장은 남는다. saves는
// 둘(Pair 성공, P AlreadyExists)이고 전파는 했으며 표지는 그대로다(O_1이 아직 값을 가린다).
TEST(PrefabApply_InnerTargetPartialSave) {
    InnerScene scene("prefab-apply-inner-partial");
    REQUIRE(scene.BuildPairNested(MidEdit::HolderScore));
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    const Guid n1[] = {FirstInstance};
    REQUIRE(SetScore(world, scene.Node(scene.instance, n1, scene.nodes.holder), EditedScore));
    REQUIRE(scene.MarkScore(n1, scene.nodes.holder));
    PrefabEditSession occupied(allocator);
    PrefabEditOpenInput opening;
    opening.set = scene.save.scene.set.Get();
    opening.placements = scene.scratch.placements.Get();
    opening.asset = FixedId(OuterId);
    opening.level = scene.scratch.level;
    REQUIRE(OpenPrefabAssetForEditing(opening, occupied));
    const Snapshot outerBefore = scene.save.Take(OuterId);
    const Snapshot pairBefore = scene.save.Take(PairId);
    PrefabApplyResult result(allocator);
    AssetDiagnostic failure;
    CHECK(ErrorOf(scene.Apply(result, PairId, n1, &failure)) == ErrorCode::AlreadyExists);
    CHECK(failure.error == ErrorCode::AlreadyExists);
    // P 열기는 중첩 Pair 배치 spawn에서 막히고 그 진단은 중첩 prefab 귀속이다(열기 규칙 그대로) —
    // 저장 오류 진단이 전파 진단에 덮이지 않았다.
    CHECK(failure.asset == FixedId(PairId));
    REQUIRE(result.saves.Size() == 2);
    CheckInnerSave(result, 0, PairId);
    CHECK(result.saves[1].asset == FixedId(OuterId));
    CHECK(!result.saves[1].saved);
    CHECK(!result.saves[1].written);
    CHECK(result.saves[1].error == ErrorCode::AlreadyExists);
    CHECK(result.written);
    CHECK(!result.saved);
    CHECK(scene.save.Take(OuterId) == outerBefore);
    CHECK(!(scene.save.Take(PairId) == pairBefore));
    const PrefabRebaseResult* own = InnerElement(result, scene.instance);
    REQUIRE(own != nullptr);
    CHECK(own->rebased);
    CHECK(scene.MarkedScore(n1, scene.nodes.holder));
    CHECK(ScoreOf(world, scene.Node(result.current, n1, scene.nodes.holder)) == EditedScore);
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.second), n1, scene.nodes.holder)) ==
          MidScore);
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.loosePair), {},
                                    scene.nodes.holder)) == EditedScore);
}

// [N1] holder 아래 추가 Component를 N에 올리면 Pair 노드가 되고 P는 저장하지 않는다(O' = O). I는
// 흡수하고(AddressChanged 없음) 레벨 SoftEntityId 참조가 그대로 새 노드로 풀린다.
TEST(PrefabApply_InnerAddedNodeKeepsSoftReference) {
    InnerScene scene("prefab-apply-inner-added-soft");
    REQUIRE(scene.BuildPairNested(MidEdit::HolderScore));
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    const ObjectHandle level = scene.save.side.level;
    const Guid n1[] = {FirstInstance};
    auto added =
        world.AddComponent<SaveComponent>(scene.Node(scene.instance, n1, scene.nodes.holder));
    REQUIRE(added);
    auto node = scene.save.side.sync->NodeGuid(added.Value());
    REQUIRE(node);
    const ObjectHandle referrer = scene.save.Spawn<SaveActor>();
    REQUIRE(!referrer.IsNull());
    auto ref = world.MakeEntityRef(allocator, added.Value(), level);
    REQUIRE(ref);
    REQUIRE(world.With<SaveActor>(
        referrer, [&](SaveActor& value) noexcept { CHECK(value.target.Assign(ref.Value())); }));
    const Snapshot outerBefore = scene.save.Take(OuterId);

    PrefabApplyResult result(allocator);
    REQUIRE(scene.Apply(result, PairId, n1));
    REQUIRE(result.saves.Size() == 1);
    CheckInnerSave(result, 0, PairId);
    CHECK(scene.save.Take(OuterId) == outerBefore);
    const PrefabRebaseResult* own = InnerElement(result, scene.instance);
    REQUIRE(own != nullptr);
    CHECK(own->rebased);
    CHECK(InnerHasIssue(own->issues.View(), AssetDiagnosticCode::PrefabAddedNodeAbsorbed));
    CHECK(!InnerHasIssue(own->issues.View(), AssetDiagnosticCode::PrefabAddedNodeAddressChanged));
    auto moved =
        FindPrefabNode(*scene.save.side.prefabs, own->current, Span<const Guid>(n1), node.Value());
    REQUIRE(moved);
    EntityRef held(allocator);
    REQUIRE(world.With<SaveActor>(referrer, [&](SaveActor& value) noexcept {
        held.entity = value.target.entity;
        CHECK(held.subPath.TryAssign(value.target.subPath.View()));
    }));
    CHECK(held.entity == ref.Value().entity);
    CHECK(world.Resolve(held, level) == moved.Value());
    CHECK(FindPrefabNode(*scene.save.side.prefabs, InnerCurrent(result, scene.loosePair),
                         node.Value()));
    PrefabPlacement next(allocator);
    REQUIRE(scene.Capture(own->current, next));
    CHECK(next.overrides.added.IsEmpty());
}

// variant P에 더한 최상위 Actor를 기준 Q(Pair)에 올리면 I의 원형 노드 ([], X)가 되고 Entity는 P에
// 올릴 때와 같은 Derive(I, X)다(AddressEntity([], X) = X — 16.29.13절 Entity).
TEST(PrefabApply_InnerTargetAddedActorToBase) {
    InnerScene scene("prefab-apply-inner-actor-base");
    REQUIRE(scene.BuildVariant());
    World& world = *scene.save.side.world;
    scene.fill.roots[0] = scene.save.Spawn<SaveActor>();
    scene.fill.rootCount = 1;
    REQUIRE(!scene.fill.roots[0].IsNull());
    auto node = scene.save.side.sync->NodeGuid(scene.fill.roots[0]);
    REQUIRE(node);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, PairId, {}));
    REQUIRE(!result.saves.IsEmpty());
    CheckInnerSave(result, 0, PairId);
    const PrefabRebaseResult* own = InnerElement(result, scene.instance);
    REQUIRE(own != nullptr);
    CHECK(own->rebased);
    auto moved = FindPrefabNode(*scene.save.side.prefabs, own->current, node.Value());
    REQUIRE(moved);
    CHECK(EntityOf(world, moved.Value()) == DerivePrefabEntityId(SecondInstance, node.Value()));
    CHECK(EntityOf(world, moved.Value()) ==
          DerivePrefabEntityId(SecondInstance, DerivePrefabAddressEntity({}, node.Value())));
    CHECK(FindPrefabNode(*scene.save.side.prefabs, InnerCurrent(result, scene.loosePair),
                         node.Value()));
    CHECK(
        FindPrefabNode(*scene.save.side.prefabs, InnerCurrent(result, scene.second), node.Value()));
}

// I가 더한 층 G(Duo) 아래 값을 G prefab에 올리면 저장은 Duo 하나이고, G는 I에 남으며 값은 원형에서
// 온다.
TEST(PrefabApply_InnerTargetInstanceAddedNested) {
    InnerScene scene("prefab-apply-inner-instance-added");
    REQUIRE(scene.BuildPairNested(MidEdit::HolderScore, false, true));
    World& world = *scene.save.side.world;
    PrefabWorld& prefabs = *scene.save.side.prefabs;
    auto extra = LayerNodeOf(prefabs, scene.instance, scene.nodes.extra);
    REQUIRE(extra);
    REQUIRE(SetScore(world, extra.Value(), EditedScore));
    const Snapshot outerBefore = scene.save.Take(OuterId);
    const Guid layer[] = {LayerNode};
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, DuoId, layer));
    REQUIRE(scene.plan.target < scene.plan.targets.Size());
    CHECK(scene.plan.targets[scene.plan.target].step == PrefabApplyTargetStep::InstanceAdded);
    REQUIRE(result.saves.Size() == 1);
    CheckInnerSave(result, 0, DuoId);
    CHECK(scene.save.Take(OuterId) == outerBefore);
    auto moved = LayerNodeOf(prefabs, result.current, scene.nodes.extra);
    REQUIRE(moved);
    CHECK(ScoreOf(world, moved.Value()) == EditedScore);
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.looseDuo), {}, scene.nodes.extra)) ==
          EditedScore);
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(LayerValues(next.overrides) == 0);
    CHECK(InnerNestedCount(next.overrides) == 1);
}

// 사이 층 P 편집기가 열려 있으면 Unsupported이고 아무것도 저장하지 않는다(T 편집기도 같다).
TEST(PrefabApply_InnerTargetOpenEditorRejected) {
    InnerScene scene("prefab-apply-inner-open-editor");
    REQUIRE(scene.BuildPairNested(MidEdit::HolderScore));
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    const Guid n1[] = {FirstInstance};
    REQUIRE(SetScore(world, scene.Node(scene.instance, n1, scene.nodes.holder), EditedScore));
    REQUIRE(scene.Plan(PairId, n1));
    const Snapshot outerBefore = scene.save.Take(OuterId);
    const Snapshot pairBefore = scene.save.Take(PairId);
    PrefabApplyResult result(allocator);
    const AssetId intermediate[] = {FixedId(OuterId)};
    PrefabApplyInput input = scene.Input();
    input.openAssets = intermediate;
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, input, result)) == ErrorCode::Unsupported);
    CHECK(result.saves.IsEmpty());
    CHECK(!result.written);
    CHECK(scene.save.Take(OuterId) == outerBefore);
    CHECK(scene.save.Take(PairId) == pairBefore);

    const AssetId target[] = {FixedId(PairId)};
    input.openAssets = target;
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, input, result)) == ErrorCode::Unsupported);
    CHECK(result.saves.IsEmpty());
    CHECK(scene.save.Take(PairId) == pairBefore);
}

// variant P와 I가 더한 G에서 G prefab에 올리면 저장 목록은 Duo 하나다(VariantAdded 아님).
TEST(PrefabApply_InnerTargetVariantInstanceAdded) {
    InnerScene scene("prefab-apply-inner-variant-instance-added");
    REQUIRE(scene.BuildVariant(true));
    World& world = *scene.save.side.world;
    auto extra = LayerNodeOf(*scene.save.side.prefabs, scene.instance, scene.nodes.extra);
    REQUIRE(extra);
    REQUIRE(SetScore(world, extra.Value(), EditedScore));
    const Snapshot variantBefore = scene.save.Take(VariantId);
    const Snapshot pairBefore = scene.save.Take(PairId);
    const Guid layer[] = {LayerNode};
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, DuoId, layer));
    REQUIRE(result.saves.Size() == 1);
    CheckInnerSave(result, 0, DuoId);
    CHECK(scene.save.Take(VariantId) == variantBefore);
    CHECK(scene.save.Take(PairId) == pairBefore);
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.looseDuo), {}, scene.nodes.extra)) ==
          EditedScore);
}

// I가 [N1] holder를 지우고 O_1에 holder score와 holder 아래 추가 Component가 있을 때 Pair에 올리면
// Pair에서 holder가 빠지고 O_1에서 그 항목들이 빠진다.
TEST(PrefabApply_InnerTargetRemovedNodeDropsIntermediate) {
    InnerScene scene("prefab-apply-inner-removed");
    REQUIRE(scene.BuildPairNested(MidEdit::HolderScoreAndPart));
    World& world = *scene.save.side.world;
    const Guid n1[] = {FirstInstance};
    const PrefabPlacement* saved = InnerNestedOf(scene.save.Asset(OuterId), FirstInstance);
    REQUIRE(saved != nullptr);
    REQUIRE(saved->overrides.values.Size() == 1);
    REQUIRE(saved->overrides.added.Size() == 1);
    const Snapshot pairBefore = scene.save.Take(PairId);
    REQUIRE(world.DestroyActor(scene.Node(scene.instance, n1, scene.nodes.holder)));
    REQUIRE(world.Settle());
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, PairId, n1));
    REQUIRE(result.saves.Size() == 2);
    CheckInnerSave(result, 0, PairId);
    CheckInnerSave(result, 1, OuterId);
    CHECK(scene.save.Take(PairId).objects < pairBefore.objects);
    const PrefabPlacement* nested = InnerNestedOf(scene.save.Asset(OuterId), FirstInstance);
    REQUIRE(nested != nullptr);
    CHECK(nested->overrides.values.IsEmpty());
    CHECK(nested->overrides.added.IsEmpty());
    CHECK(nested->overrides.removed.IsEmpty());
    CHECK(!FindPrefabNode(*scene.save.side.prefabs, InnerCurrent(result, scene.loosePair),
                          scene.nodes.holder));
    CHECK(!FindPrefabNode(*scene.save.side.prefabs, InnerCurrent(result, scene.second),
                          Span<const Guid>(n1), scene.nodes.holder));
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.removed.IsEmpty());
    CHECK(next.overrides.added.IsEmpty());
}

// 빼기 실패: O_1 값이 올릴 값의 진조상이거나 올릴 key 필드에 O_1 통째 값이 있으면
// InvalidArgument·NeedsReview이고 아무 패키지도 바뀌지 않는다. O_1은 저장 뒤 패키지 메모리에서
// 그 모양으로 고친다(수집은 그런 집합을 만들지 않는다 — 스키마가 바뀐 자리의 모의).
TEST(PrefabApply_InnerTargetSubtractFailsBeforeSave) {
    const Guid pointField = FieldOf<PrefabOverrideActor>("point");
    const Guid markersField = FieldOf<PrefabOverrideActor>("markers");
    for (const bool keyed : {false, true}) {
        InnerScene scene(keyed ? "prefab-apply-inner-subtract-mixed"
                               : "prefab-apply-inner-subtract-ancestor");
        REQUIRE(scene.BuildProbe());
        World& world = *scene.save.side.world;
        Allocator& allocator = scene.save.scene.env.allocator;
        PrefabAsset* outer = scene.save.Asset(OuterId);
        REQUIRE(outer != nullptr);
        REQUIRE(outer->nested.Size() == 1);
        PrefabOverrideSet& o = outer->nested[0].overrides;
        REQUIRE(o.values.Size() == 1);
        REQUIRE(o.values[0].path.Size() == 2);
        REQUIRE(o.values[0].path[0] == pointField);
        REQUIRE(o.values[0].path.TryResize(1));
        if (keyed) {
            o.values[0].path[0] = markersField;
        }

        const Guid n1[] = {FirstInstance};
        const ObjectHandle probe = scene.Node(scene.instance, n1, scene.probe);
        if (keyed) {
            auto added = world.With<PrefabOverrideActor>(probe, [](PrefabOverrideActor& value) {
                return value.markers.Add(InnerMarker).IsOk();
            });
            REQUIRE(added && added.Value());
        } else {
            REQUIRE(InnerSetPoint(world, probe, PointX, 0));
        }

        const Snapshot outerBefore = scene.save.Take(OuterId);
        const Snapshot probeBefore = scene.save.Take(ProbeId);
        PrefabApplyResult result(allocator);
        CHECK(ErrorOf(scene.Apply(result, ProbeId, n1)) == ErrorCode::InvalidArgument);
        CHECK(InnerHasIssue(result.issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview));
        CHECK(result.saves.IsEmpty());
        CHECK(!result.written);
        CHECK(result.rebased.IsEmpty());
        CHECK(scene.save.Take(OuterId) == outerBefore);
        CHECK(scene.save.Take(ProbeId) == probeBefore);
    }
}

// 같은 Pair를 [N1]·[N2]로 품을 때 (Pair, [N1])에 올리면 [N2]에도 보이고 O_{N2}는 그대로다(O_1만
// 빠진다).
TEST(PrefabApply_InnerTargetSharedNested) {
    InnerScene scene("prefab-apply-inner-shared");
    REQUIRE(scene.BuildPairNested(MidEdit::TargetScore, true));
    World& world = *scene.save.side.world;
    const Guid n1[] = {FirstInstance};
    const Guid n2[] = {SecondNested};
    REQUIRE(SetScore(world, scene.Node(scene.instance, n1, scene.nodes.target), EditedScore));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, PairId, n1));
    REQUIRE(result.saves.Size() == 2);
    CheckInnerSave(result, 0, PairId);
    CheckInnerSave(result, 1, OuterId);
    const PrefabAsset* outer = scene.save.Asset(OuterId);
    const PrefabPlacement* first = InnerNestedOf(outer, FirstInstance);
    const PrefabPlacement* other = InnerNestedOf(outer, SecondNested);
    REQUIRE(first != nullptr);
    REQUIRE(other != nullptr);
    CHECK(first->overrides.values.IsEmpty());
    CHECK(other->overrides.values.Size() == 1);
    const PrefabInstanceId sibling = InnerCurrent(result, scene.second);
    CHECK(ScoreOf(world, scene.Node(sibling, n1, scene.nodes.target)) == EditedScore);
    CHECK(ScoreOf(world, scene.Node(sibling, n2, scene.nodes.target)) == MidScore);
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.loosePair), {},
                                    scene.nodes.target)) == EditedScore);
}

// Link 본문 anchor가 Link 중첩 [M1] holder를 SoftEntityId로 가리키는 값을 Link에 올리면 T frame
// 값이 저장되어 전파 뒤 I·I2에서 각자의 holder로 풀린다. P는 저장하지 않는다.
TEST(PrefabApply_InnerTargetSoftEntityToNested) {
    InnerScene scene("prefab-apply-inner-soft-nested");
    REQUIRE(scene.BuildTwoLevels());
    World& world = *scene.save.side.world;
    const Guid n1[] = {FirstInstance};
    const Guid path[] = {FirstInstance, MidNested};
    const ObjectHandle anchor = scene.Node(scene.instance, n1, scene.anchor);
    const ObjectHandle holder = scene.Node(scene.instance, path, scene.nodes.holder);
    REQUIRE(SetSoftEntity(world, anchor, EntityOf(world, holder)));
    const Snapshot outerBefore = scene.save.Take(OuterId);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, LinkId, n1));
    REQUIRE(result.saves.Size() == 1);
    CheckInnerSave(result, 0, LinkId);
    CHECK(scene.save.Take(OuterId) == outerBefore);
    for (const PrefabInstanceId id : {result.current, InnerCurrent(result, scene.second)}) {
        CHECK(SoftEntityOf(world, scene.Node(id, n1, scene.anchor)) ==
              EntityOf(world, scene.Node(id, path, scene.nodes.holder)));
    }

    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.values.IsEmpty());
}

// variant P에 더한 최상위 Actor를 기준 Q에 올리면 V는 뺄 것이 없어(O' = O) 저장 목록은 Pair 하나다.
TEST(PrefabApply_InnerTargetSkipsUnchangedIntermediate) {
    InnerScene scene("prefab-apply-inner-skips");
    REQUIRE(scene.BuildVariant());
    scene.fill.roots[0] = scene.save.Spawn<SaveActor>();
    scene.fill.rootCount = 1;
    REQUIRE(!scene.fill.roots[0].IsNull());
    const Snapshot variantBefore = scene.save.Take(VariantId);
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, PairId, {}));
    REQUIRE(result.saves.Size() == 1);
    CheckInnerSave(result, 0, PairId);
    CHECK(result.saved);
    CHECK(scene.save.Take(VariantId) == variantBefore);
    const PrefabAsset* variant = scene.save.Asset(VariantId);
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.values.Size() == 1);
}

// plan 불일치: 호출자 plan의 기준 목표가 준비 입력과 다르거나, plan 뒤 사이 층 P가 저장돼 목표 표가
// 바뀌면 InvalidArgument이고 Pair는 그대로다.
TEST(PrefabApply_InnerTargetPlanMismatch) {
    InnerScene scene("prefab-apply-inner-plan-mismatch");
    REQUIRE(scene.BuildPairNested(MidEdit::HolderScore));
    World& world = *scene.save.side.world;
    Allocator& allocator = scene.save.scene.env.allocator;
    const Guid n1[] = {FirstInstance};
    const ObjectHandle keeperNode = scene.Node(scene.instance, {}, scene.keeper);
    REQUIRE(SetScore(world, scene.Node(scene.instance, n1, scene.nodes.holder), EditedScore));
    REQUIRE(SetScore(world, keeperNode, MidScore));
    REQUIRE(scene.Plan(PairId, n1));
    const Snapshot pairBefore = scene.save.Take(PairId);

    // 호출자 plan은 P 기준이고 준비 입력은 Pair 목표다.
    PrefabApplyResult result(allocator);
    PrefabApplyInput input = scene.Input();
    input.plan = &scene.base;
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, input, result)) == ErrorCode::InvalidArgument);
    CHECK(result.saves.IsEmpty());
    CHECK(scene.save.Take(PairId) == pairBefore);

    // plan 뒤 keeper score만 P에 올려 P를 바꾼다(I는 전파로 갱신된다).
    PrefabApplyPlanInput rootPrepare;
    PrefabApplyPlan rootBase(allocator);
    PrefabApplyPlan rootPlan(allocator);
    REQUIRE(scene.PlanInto(OuterId, {}, rootPrepare, rootBase, rootPlan));
    usize keeperValue = rootPlan.set.values.Size();
    for (usize index = 0; index < rootPlan.set.values.Size(); ++index) {
        const PrefabValueOverride& value = rootPlan.set.values[index];
        if (rootPlan.set.addresses[value.address - 1].node == scene.keeper) {
            keeperValue = index;
        }
    }

    REQUIRE(keeperValue < rootPlan.set.values.Size());
    const PrefabOverrideEntryRef picked[] = {{Kind::Value, static_cast<uint32>(keeperValue)}};
    PrefabApplyInput rootInput = scene.Input(picked);
    rootInput.prepare = &rootPrepare;
    rootInput.plan = &rootPlan;
    PrefabApplyResult rootResult(allocator);
    REQUIRE(ApplyPrefabInstance(allocator, rootInput, rootResult));
    REQUIRE(rootResult.saves.Size() == 1);

    input = scene.Input();
    input.instance = rootResult.current;
    CHECK(ErrorOf(ApplyPrefabInstance(allocator, input, result)) == ErrorCode::InvalidArgument);
    CHECK(result.saves.IsEmpty());
    CHECK(!result.written);
    CHECK(scene.save.Take(PairId) == pairBefore);
}

// variant P의 V가 더한 G1(Duo) extra score를 V가 덮을 때 Duo에 올리면(VariantAdded 걸음 — V 주소는
// 머리 G1을 지닌다) V에서 빠지고 I2·따로 놓은 Duo도 새 값을 본다.
TEST(PrefabApply_InnerTargetVariantAddedIntermediate) {
    InnerScene scene("prefab-apply-inner-variant-added");
    REQUIRE(scene.BuildVariant(false, true));
    World& world = *scene.save.side.world;
    PrefabWorld& prefabs = *scene.save.side.prefabs;
    auto extra = LayerNodeOf(prefabs, scene.instance, scene.nodes.extra, VariantNestedNode);
    REQUIRE(extra);
    REQUIRE(ScoreOf(world, extra.Value()) == VariantScore);
    REQUIRE(SetScore(world, extra.Value(), EditedScore));
    const Guid g1[] = {VariantNestedNode};
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, DuoId, g1));
    REQUIRE(scene.plan.target < scene.plan.targets.Size());
    CHECK(scene.plan.targets[scene.plan.target].step == PrefabApplyTargetStep::VariantAdded);
    REQUIRE(result.saves.Size() == 2);
    CheckInnerSave(result, 0, DuoId);
    CheckInnerSave(result, 1, VariantId);
    const PrefabAsset* variant = scene.save.Asset(VariantId);
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.values.IsEmpty());
    CHECK(InnerNestedCount(variant->overrides) == 1);
    auto sibling = LayerNodeOf(prefabs, InnerCurrent(result, scene.second), scene.nodes.extra,
                               VariantNestedNode);
    REQUIRE(sibling);
    CHECK(ScoreOf(world, sibling.Value()) == EditedScore);
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.looseDuo), {}, scene.nodes.extra)) ==
          EditedScore);
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.values.IsEmpty());
}

// P → [N1] Variant(Pair 기준)에서 Pair에 올리면 걸음은 Nested 뒤 Base(접두 [N1])이고, V와 O_1이
// 모두 holder score를 잃는다(저장은 Pair → Variant → P).
TEST(PrefabApply_InnerTargetNestedVariantBase) {
    InnerScene scene("prefab-apply-inner-nested-variant-base");
    REQUIRE(scene.BuildNestedVariant());
    World& world = *scene.save.side.world;
    const Guid n1[] = {FirstInstance};
    const ObjectHandle holder = scene.Node(scene.instance, n1, scene.nodes.holder);
    REQUIRE(ScoreOf(world, holder) == MidScore);
    REQUIRE(SetScore(world, holder, EditedScore));
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, PairId, n1));
    REQUIRE(scene.plan.target < scene.plan.targets.Size());
    const PrefabApplyTarget& target = scene.plan.targets[scene.plan.target];
    CHECK(target.step == PrefabApplyTargetStep::Base);
    REQUIRE(target.parent < scene.plan.targets.Size());
    CHECK(scene.plan.targets[target.parent].step == PrefabApplyTargetStep::Nested);
    REQUIRE(result.saves.Size() == 3);
    CheckInnerSave(result, 0, PairId);
    CheckInnerSave(result, 1, VariantId);
    CheckInnerSave(result, 2, OuterId);
    const PrefabAsset* variant = scene.save.Asset(VariantId);
    REQUIRE(variant != nullptr);
    CHECK(variant->overrides.values.IsEmpty());
    const PrefabPlacement* nested = InnerNestedOf(scene.save.Asset(OuterId), FirstInstance);
    REQUIRE(nested != nullptr);
    CHECK(nested->overrides.values.IsEmpty());
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.second), n1, scene.nodes.holder)) ==
          EditedScore);
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.loosePair), {},
                                    scene.nodes.holder)) == EditedScore);
}

// key 항목: O_1이 덮던 scores[ProbeKey]를 I에서 고쳐 Probe에 올리면 O_1 key가 빠지고 I2도 새 값을
// 본다.
TEST(PrefabApply_InnerTargetSubtractsKey) {
    InnerScene scene("prefab-apply-inner-key");
    REQUIRE(scene.BuildProbe(true));
    World& world = *scene.save.side.world;
    const Guid n1[] = {FirstInstance};
    const PrefabPlacement* saved = InnerNestedOf(scene.save.Asset(OuterId), FirstInstance);
    REQUIRE(saved != nullptr);
    REQUIRE(saved->overrides.keys.Size() == 1);
    auto scoreAt = [&](ObjectHandle actor) noexcept {
        auto read = world.With<PrefabOverrideActor>(actor, [](PrefabOverrideActor& value) noexcept {
            const int32* found = value.scores.Find(ProbeKey);
            return found != nullptr ? *found : -1;
        });
        CHECK(read);
        return read ? read.Value() : -1;
    };
    const ObjectHandle probe = scene.Node(scene.instance, n1, scene.probe);
    REQUIRE(scoreAt(probe) == MidScore);
    auto edited = world.With<PrefabOverrideActor>(probe, [](PrefabOverrideActor& value) noexcept {
        return value.scores.InsertOrAssign(ProbeKey, EditedScore).IsOk();
    });
    REQUIRE(edited && edited.Value());
    PrefabApplyResult result(scene.save.scene.env.allocator);
    REQUIRE(scene.Apply(result, ProbeId, n1));
    REQUIRE(result.saves.Size() == 2);
    CheckInnerSave(result, 0, ProbeId);
    CheckInnerSave(result, 1, OuterId);
    const PrefabPlacement* nested = InnerNestedOf(scene.save.Asset(OuterId), FirstInstance);
    REQUIRE(nested != nullptr);
    CHECK(nested->overrides.keys.IsEmpty());
    CHECK(scoreAt(scene.Node(InnerCurrent(result, scene.second), n1, scene.probe)) == EditedScore);
    PrefabPlacement next(scene.save.scene.env.allocator);
    REQUIRE(scene.Capture(result.current, next));
    CHECK(next.overrides.keys.IsEmpty());
}

// T 디스크 저장 실패: Pair 메모리는 바뀌어(written) 전파하지만 사이 층은 저장하지 않고 멈춘다.
// saves는 하나이고 표지는 그대로이며 저장 오류를 돌려준다.
TEST(PrefabApply_InnerTargetDiskFailureStops) {
    InnerScene scene("prefab-apply-inner-disk-failure");
    REQUIRE(scene.BuildPairNested(MidEdit::HolderScore));
    World& world = *scene.save.side.world;
    const Guid n1[] = {FirstInstance};
    REQUIRE(SetScore(world, scene.Node(scene.instance, n1, scene.nodes.holder), EditedScore));
    REQUIRE(scene.MarkScore(n1, scene.nodes.holder));
    REQUIRE(scene.Plan(PairId, n1));
    const Snapshot outerBefore = scene.save.Take(OuterId);
    auto& files = scene.save.scene.project.files;
    files.faults.failWriteCall = files.WriteCalls() + 1;
    PrefabApplyResult result(scene.save.scene.env.allocator);
    const ErrorCode error =
        ErrorOf(ApplyPrefabInstance(scene.save.scene.env.allocator, scene.Input(), result));
    files.faults.failWriteCall = 0;
    CHECK(error != ErrorCode::None);
    REQUIRE(result.saves.Size() == 1);
    CHECK(result.saves[0].asset == FixedId(PairId));
    CHECK(result.saves[0].written);
    CHECK(!result.saves[0].saved);
    CHECK(result.saves[0].error == error);
    CHECK(result.written);
    CHECK(!result.saved);
    CHECK(scene.save.Take(OuterId) == outerBefore);
    const PrefabRebaseResult* own = InnerElement(result, scene.instance);
    REQUIRE(own != nullptr);
    CHECK(own->rebased);
    CHECK(scene.MarkedScore(n1, scene.nodes.holder));
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.loosePair), {},
                                    scene.nodes.holder)) == EditedScore);
    CHECK(ScoreOf(world, scene.Node(InnerCurrent(result, scene.second), n1, scene.nodes.holder)) ==
          MidScore);
}

} // namespace rocks::prefab_placement_test::apply_inner_file
