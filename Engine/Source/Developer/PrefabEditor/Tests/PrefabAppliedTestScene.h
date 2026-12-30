#pragma once

#include <Object/PathKey.h>
#include <Prefab/PrefabOverride.generated.h>
#include <PrefabEditor/PrefabApply.h>
#include <PrefabEditor/PrefabApplyPlan.h>
#include <WorldTestFixtures/CommandFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include <string.h>
#include "PrefabLayeredTestScene.h"

// Apply·Make variant 시험의 공용 장면·도우미다(Docs/Design/Prefab/19-Pf7c2Apply.ko.md 16.29.12절,
// 21-Pf7dMakeVariant.ko.md 16.30.5절 — PrefabApplyTests.cpp·PrefabMakeVariantTests.cpp가 함께
// 쓴다): P(Outer) 저작과 원 World I·I2 배치, 추가 Actor·명시 표지를 주는 sync fill, 적용 전용
// World, 값·key·추가 항목 찾기.
namespace rocks::prefab_placement_test::applied_test {

using namespace layered_test;
using world_fixture::CommandProbeComponent;
using world_fixture::PrefabOverrideActor;

using Kind = PrefabOverrideEntryKind;

// 시험 값이다.
inline constexpr int32 EditedValue = 23;
inline constexpr int32 SecondValue = 29;
inline constexpr int32 NestedScore = 37;
inline constexpr int32 BodyScore = 31;
inline constexpr int32 VariantScore = 41;
inline constexpr int32 InstanceOnlyValue = 5;
// keeper markers에 더하는 key다(올리는 것과 남기는 것).
inline constexpr uint32 AppliedMarker = 7;
inline constexpr uint32 KeptMarker = 9;
// keeper(PrefabOverrideActor)의 CommandProbeComponent NodeGuid다.
inline constexpr Guid ProbeNode{0x41505052ull, 1};
// 저장 중첩 N holder에 저장 전에 더한 SaveComponent의 NodeGuid다(O_N 추가 노드).
inline constexpr Guid NestedPartNode{0x4150584eull, 1};
// P(Outer)를 중첩으로 품은 prefab Q와 그 중첩 NodeGuid다.
inline constexpr uint64 HolderId = 5746;
inline constexpr const char* HolderPath = "/Game/Prefabs/Holder";
inline constexpr Guid HolderNested{0x41504851ull, 1};
// 같은 층 G를 같은 transform·다른 transform으로 가진 인스턴스다(추가 중첩 흡수 시험).
inline constexpr Guid SameLayerInstance{0x4150414cull, 1};
inline constexpr Guid MovedLayerInstance{0x4150414cull, 2};
// 같은 층 G를 다른 prefab(Pair)으로 가진 인스턴스다.
inline constexpr Guid OtherPrefabLayerInstance{0x4150414cull, 3};
// 흡수하지 않고 남는 둘째 층 G2다(일부 흡수 시험).
inline constexpr Guid KeptLayerNode{0x4150414cull, 0x10};
// 적용 전용 World와 Tryout World의 salt다.
inline constexpr uint64 ScratchSalt = 3;
inline constexpr uint64 TryoutSalt = 5;

// 원 World sync의 fill이다: instanceGuid 추적 항목에 더한 최상위 Actor와 명시 표지를 준다.
struct AppliedFill {
    Guid instanceGuid;
    ObjectHandle roots[1];
    usize rootCount = 0;
    const PrefabExplicitOverrides* marks = nullptr;

    static Result<void> Fill(PrefabInstanceId, const PrefabInstanceRecord& record,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        const auto* self = static_cast<const AppliedFill*>(user);
        if (record.instanceGuid == self->instanceGuid) {
            input.addedRoots = Span<const ObjectHandle>(self->roots, self->rootCount);
            input.explicitOverrides = self->marks;
        }

        return Result<void>::Success();
    }
};

// 세션 입력 fill이 늘 실패한다(전파 원소 실패 시험).
inline Result<void> AppliedFailingSessionFill(PrefabEditSession&, PrefabInstanceId,
                                              PrefabPlacementCaptureInput&, void*) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

// 추적 인스턴스 id의 Actor와 roots를 파괴하고 Settle한다.
inline bool AppliedDestroy(World& world, PrefabWorld& prefabs, PrefabInstanceId id,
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

// key 정규형 byte다(UInt32).
inline Array<uint8> AppliedKey(Allocator& allocator, uint32 number) noexcept {
    Array<uint8> wire(allocator);
    PathKeyValue key;
    key.kind = ValueKind::UInt32;
    key.unsignedInteger = number;
    CHECK(AppendPathKey(key, wire));
    return wire;
}

// 전파 결과에서 old의 지금 id다(없으면 old).
inline PrefabInstanceId AppliedCurrent(const PrefabApplyResult& result,
                                       PrefabInstanceId old) noexcept {
    for (const PrefabRebaseResult& rebased : result.rebased) {
        if (rebased.old == old) {
            return rebased.current;
        }
    }

    return old;
}

// 전파 결과에서 old의 원소다(없으면 null).
inline const PrefabRebaseResult* AppliedElement(const PrefabApplyResult& result,
                                                PrefabInstanceId old) noexcept {
    for (const PrefabRebaseResult& rebased : result.rebased) {
        if (rebased.old == old) {
            return &rebased;
        }
    }

    return nullptr;
}

inline bool AppliedHasIssue(Span<const PrefabOverrideIssue> issues,
                            AssetDiagnosticCode code) noexcept {
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == code) {
            return true;
        }
    }

    return false;
}

inline int32 AppliedValueOf(World& world, ObjectHandle actor) noexcept {
    auto value = world.With<PrefabOverrideActor>(
        actor, [](PrefabOverrideActor& keeper) noexcept { return keeper.value; });
    CHECK(value);
    return value ? value.Value() : -1;
}

inline bool AppliedSetValue(World& world, ObjectHandle actor, int32 value) noexcept {
    return world
        .With<PrefabOverrideActor>(
            actor, [&](PrefabOverrideActor& keeper) noexcept { keeper.value = value; })
        .IsOk();
}

inline bool AppliedAddMarker(World& world, ObjectHandle actor, uint32 marker) noexcept {
    auto added = world.With<PrefabOverrideActor>(actor, [&](PrefabOverrideActor& keeper) noexcept {
        return keeper.markers.Add(marker).IsOk();
    });
    return added && added.Value();
}

inline bool AppliedHasMarker(World& world, ObjectHandle actor, uint32 marker) noexcept {
    auto found = world.With<PrefabOverrideActor>(actor, [&](PrefabOverrideActor& keeper) noexcept {
        return keeper.markers.Contains(marker);
    });
    CHECK(found);
    return found && found.Value();
}

// actor의 첫 T Component다(없으면 null).
template <typename T>
inline ObjectHandle AppliedComponentOf(Allocator& allocator, World& world,
                                       ObjectHandle actor) noexcept {
    Array<ObjectHandle> all(allocator);
    auto read = world.With<Actor>(
        actor, [&](Actor& owner) noexcept { return all.TryAppend(owner.Components()).IsOk(); });
    CHECK(read && read.Value());
    for (const ObjectHandle component : all) {
        if (world.With<T>(component, [](T&) noexcept {})) {
            return component;
        }
    }

    return ObjectHandle{};
}

// component의 sibling을 target으로 쓴다.
inline bool AppliedLink(World& world, ObjectHandle component, ObjectHandle target) noexcept {
    return world
        .With<SaveComponent>(component,
                             [&](SaveComponent& value) noexcept {
                                 return world.Objects().SetReference(world.Access(), component,
                                                                     value.sibling, target);
                             })
        .IsOk();
}

inline int32 AppliedInstanceOnlyOf(World& world, ObjectHandle probe) noexcept {
    auto value = world.With<CommandProbeComponent>(
        probe, [](CommandProbeComponent& value) noexcept { return value.instanceOnly; });
    CHECK(value);
    return value ? value.Value() : -1;
}

// set에서 주소 노드가 node이고 최상위 필드가 field인 값 항목 위치다(없으면 values 수).
inline usize AppliedValueAt(const PrefabOverrideSet& set, const Guid& node,
                            const Guid& field) noexcept {
    for (usize index = 0; index < set.values.Size(); ++index) {
        const PrefabValueOverride& value = set.values[index];
        if (set.addresses[value.address - 1].node == node && value.path[0] == field) {
            return index;
        }
    }

    return set.values.Size();
}

// set에서 key byte가 key인 key 항목 위치다(없으면 keys 수).
inline usize AppliedKeyAt(const PrefabOverrideSet& set, Span<const uint8> key) noexcept {
    for (usize index = 0; index < set.keys.Size(); ++index) {
        const Span<const uint8> held = set.keys[index].key.View();
        if (held.Size() == key.Size() && memcmp(held.Data(), key.Data(), key.Size()) == 0) {
            return index;
        }
    }

    return set.keys.Size();
}

// set에서 NodeGuid가 node인 추가 항목 위치다(없으면 added 수).
inline usize AppliedAddedAt(const PrefabOverrideSet& set, const Guid& node) noexcept {
    for (usize index = 0; index < set.added.Size(); ++index) {
        if (set.addresses[set.archetypeNodes + index].node == node) {
            return index;
        }
    }

    return set.added.Size();
}

inline usize AppliedNestedCount(const PrefabOverrideSet& set) noexcept {
    usize count = 0;
    for (const PrefabAddedNode& node : set.added) {
        count += node.kind == PrefabAddedNodeKind::NestedInstance ? 1 : 0;
    }

    return count;
}

// P(Outer) = 본문 keeper(PrefabOverrideActor + CommandProbeComponent ProbeNode)·doomed(SaveActor) +
// 저장 중첩 Pair N(FirstInstance — holder에 SaveComponent NestedPartNode, O_N 추가 노드). 저작
// Actor·중첩은 저장 뒤 치운다. 원 World에 I(SecondInstance — layered면 층 G = Duo)와
// I2(ThirdInstance)를 놓고, 원 World sync는 I에 더한 최상위 Actor와 명시 표지를 주는 fill로 다시
// 둔다. 적용 전용 World는 따로 연다. overrides가 있으면 I를 그 배치 집합으로 놓는다(layered 무시).
struct AppliedScene {
    explicit AppliedScene(const char* name) noexcept : save(name), scratch(save.scene) {
    }

    bool Build(bool layered = false, const PrefabOverrideSet* overrides = nullptr) noexcept {
        if (!save.ready || !AuthorPairAndDuo(save, nodes) || !AuthorOuter()) {
            return false;
        }

        auto placed = overrides != nullptr
                          ? save.Place(SecondInstance, OuterId, At(0.0, SecondY, 0.0), overrides)
                      : layered ? PlaceLayered(save, SecondInstance, OuterId, At(0.0, SecondY, 0.0))
                                : save.Place(SecondInstance, OuterId, At(0.0, SecondY, 0.0));
        auto other = save.Place(ThirdInstance, OuterId, At(0.0, -SecondY, 0.0));
        if (!placed || !other) {
            return false;
        }

        instance = placed.Value();
        second = other.Value();
        return StartScratch();
    }

    // P 저작·치우기와 원 World sync 다시 두기다.
    bool AuthorOuter() noexcept {
        World& world = *save.side.world;
        PrefabWorld& prefabs = *save.side.prefabs;
        Allocator& allocator = save.scene.env.allocator;
        auto nested = save.Place(FirstInstance, PairId, At(FirstX, 0.0, 0.0));
        if (!nested) {
            return false;
        }

        auto nestedHolder = FindPrefabNode(prefabs, nested.Value(), nodes.holder);
        if (!nestedHolder) {
            return false;
        }

        auto part = world.AddComponent<SaveComponent>(nestedHolder.Value());
        const ObjectHandle keeperActor = save.Spawn<PrefabOverrideActor>();
        const ObjectHandle doomedActor = save.Spawn<SaveActor>();
        if (!part || keeperActor.IsNull() || doomedActor.IsNull()) {
            return false;
        }

        auto probe = world.AddComponent<CommandProbeComponent>(keeperActor);
        if (!probe) {
            return false;
        }

        // 형 바꿈 시험(Docs/Design/Prefab 16.41절)만 score를 본문에 남긴다(기본 0은 저장하지
        // 않는다).
        if (doomedScore != 0 && !world.With<SaveActor>(doomedActor, [&](SaveActor& value) noexcept {
                value.score = doomedScore;
            })) {
            return false;
        }

        GuidFill nestedGuids{nested.Value(), part.Value(), NestedPartNode};
        GuidFill bodyGuids{PrefabInstanceId{}, probe.Value(), ProbeNode};
        const PrefabInstanceId ids[] = {nested.Value()};
        const ObjectHandle roots[] = {keeperActor, doomedActor};
        PrefabSaveInput input = save.Input(ids, roots);
        input.inputs = nestedGuids.Inputs();
        input.guids = PrefabNodeGuids{&GuidFill::Lookup, &bodyGuids};
        if (!save.Save(input)) {
            return false;
        }

        keeper = EntityOf(world, keeperActor);
        doomed = EntityOf(world, doomedActor);
        if (!AppliedDestroy(world, prefabs, nested.Value(), roots)) {
            return false;
        }

        return ResetSync(allocator);
    }

    // 원 World sync를 AppliedFill로 다시 둔다.
    bool ResetSync(Allocator& allocator) noexcept {
        save.side.sync.Reset();
        fill.instanceGuid = SecondInstance;
        fill.marks = &marks;
        auto synced = PrefabPlacementSync::Create(allocator, *save.side.placements,
                                                  PrefabPlacementInputs{&AppliedFill::Fill, &fill});
        if (!synced) {
            return false;
        }

        save.side.sync = Move(synced.Value());
        return true;
    }

    bool StartScratch() noexcept {
        return scratch.Start(ScratchSalt) && scratch.Open().IsOk();
    }

    // P를 품은 Q(HolderId — 중첩 HolderNested 하나, 본문 없음)를 저작하고 치운다.
    bool AuthorHolder() noexcept {
        if (!save.NewPrefab(HolderId, HolderPath)) {
            return false;
        }

        auto nested = save.Place(HolderNested, OuterId, Transform{});
        if (!nested) {
            return false;
        }

        const PrefabInstanceId ids[] = {nested.Value()};
        return save.Save(save.Input(ids), HolderId) &&
               AppliedDestroy(*save.side.world, *save.side.prefabs, nested.Value());
    }

    ObjectHandle Node(PrefabInstanceId id, const Guid& node) noexcept {
        auto found = FindPrefabNode(*save.side.prefabs, id, node);
        CHECK(found);
        return found ? found.Value() : ObjectHandle{};
    }

    // 중첩 N(FirstInstance) 안 노드다.
    ObjectHandle NestedNode(PrefabInstanceId id, const Guid& node) noexcept {
        const Guid path[] = {FirstInstance};
        auto found = FindPrefabNode(*save.side.prefabs, id, Span<const Guid>(path), node);
        CHECK(found);
        return found ? found.Value() : ObjectHandle{};
    }

    // 준비 입력을 sync fill로 채워 I를 모은다.
    bool Plan(bool variant = false) noexcept {
        const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(instance);
        if (record == nullptr) {
            return false;
        }

        prepare = PrefabApplyPlanInput{};
        prepare.variant = variant;
        return save.side.sync->FillCaptureInput(instance, *record, prepare.capture) &&
               PlanPrefabApply(*save.side.prefabs, instance, prepare, plan, &planIssues);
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

    // 모으고 올린다(selection이 비면 Applicable 전부).
    Result<void> Apply(PrefabApplyResult& result, Span<const PrefabOverrideEntryRef> selection = {},
                       bool variant = false, AssetDiagnostic* failure = nullptr) noexcept {
        if (!Plan(variant)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return ApplyPrefabInstance(save.scene.env.allocator, Input(selection), result, failure);
    }

    // id의 다음 수집 집합이다(sync fill 입력).
    bool Capture(PrefabInstanceId id, PrefabPlacement& out) noexcept {
        const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(id);
        PrefabPlacementCaptureInput input;
        return record != nullptr && save.side.sync->FillCaptureInput(id, *record, input) &&
               CapturePrefabPlacement(*save.side.prefabs, id, input, out);
    }

    // 지금 P의 contentRevision이다.
    ContentHash Revision(uint64 asset = OuterId) noexcept {
        const PrefabAsset* value = save.Asset(asset);
        CHECK(value != nullptr);
        return value != nullptr ? value->contentRevision : ContentHash{};
    }

    SaveScene save;
    EditorSide scratch;
    Authored nodes;
    // 0이 아니면 P 본문 SaveActor의 score다(Build 전에 둔다).
    int32 doomedScore = 0;
    Guid keeper;
    Guid doomed;
    PrefabInstanceId instance;
    PrefabInstanceId second;
    AppliedFill fill{};
    PrefabExplicitOverrides marks{save.scene.env.allocator};
    PrefabApplyPlanInput prepare;
    PrefabApplyPlan plan{save.scene.env.allocator};
    Array<PrefabOverrideIssue> planIssues{save.scene.env.allocator};
};

// P가 바뀌지 않았고 I가 그대로 살아 있는지 본다.
inline void CheckAppliedUnchanged(AppliedScene& scene, const Snapshot& before,
                                  const PrefabApplyResult& result) noexcept {
    CHECK(scene.save.Take(OuterId) == before);
    CHECK(!result.saved);
    CHECK(!result.written);
    CHECK(result.rebased.IsEmpty());
    CHECK(scene.save.side.prefabs->FindInstance(scene.instance) != nullptr);
}

} // namespace rocks::prefab_placement_test::applied_test
