#include "PrefabPlacementTestScene.h"

#include <LevelAssetsEditor/LevelEditing.h>
#include <Prefab/PrefabInstance.h>
#include <PrefabEditor/PrefabPlacementCopy.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>

// 편집기 인스턴스 복사·Tryout 복제 전 sync·편집 World 게임 hook 시험이다(Docs/Design/Prefab/
// 11-Pf5Placement.ko.md 14.9절 PF5g2). 복사는 같은 Level에 새 추적 열쇠·파생 Entity ID로 override를
// 그대로 옮긴다. Tryout 복제 전 sync는 편집 중 옮긴 transform을 배치 기록에 담고, 저장 길로 만든
// 본문·행을 Tryout World에 편입하면(ST10 전 모의 복제) 펼친 Actor ID·추적 열쇠가 편집 World와 같다.
// 편집 World에서 연 레벨의 배치 펼치기는 등록만 하고 게임 hook을 부르지 않는다.

namespace rocks::prefab_placement_copy_tests_file {

using namespace prefab_placement_test;
using world_fixture::PrefabLifecycleComponent;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
// 원형에 더한 hook 계수 Component의 NodeGuid다.
constexpr Guid LifecycleNode{0x4c494645ull, 1};
// 편집 세션 fill이 새 추가 노드에 주는 NodeGuid다(sync 기본 표의 무작위 값과 다르다).
constexpr Guid SessionNode{0x53455353ull, 7};

Result<Guid> LifecycleNodeGuid(ObjectHandle, void*) noexcept {
    return Result<Guid>::Success(LifecycleNode);
}

Result<Guid> SessionNodeGuid(ObjectHandle, void*) noexcept {
    return Result<Guid>::Success(SessionNode);
}

// 편집 세션 fill: 부른 수를 세고 guids를 세션 표로 바꾼다.
Result<void> SessionFill(PrefabInstanceId, const PrefabInstanceRecord&,
                         PrefabPlacementCaptureInput& input, void* user) noexcept {
    ++*static_cast<uint32*>(user);
    input.guids.nodeGuid = &SessionNodeGuid;
    input.guids.user = nullptr;
    return Result<void>::Success();
}

// 인스턴스 id의 펼친 Actor ID가 모두 DerivePrefabEntityId(instance, 원형 노드)인지다.
bool EntitiesDerivedFrom(EditorSide& side, PrefabInstanceId id, Guid instance) noexcept {
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(id);
    const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(side.source);
    auto archetype = archetypes.resolve(FixedId(PrefabId), nullptr, archetypes.user);
    if (record == nullptr || record->actors.IsEmpty() || !archetype) {
        return false;
    }

    const Span<const PrefabNodeInfo> nodes = archetype.Value().archetype->NodeInfo();
    for (const ObjectHandle actor : record->actors) {
        const Guid entity = side.world->GetEntityId(actor);
        bool derived = false;
        for (const PrefabNodeInfo& node : nodes) {
            derived = derived || entity == DerivePrefabEntityId(instance, node.node);
        }

        if (!derived) {
            return false;
        }
    }

    return true;
}

// level 배치 기록 첫 원소의 transform 이동 값이다(없으면 원점 밖 표지).
Vec3d FirstPlacementTranslation(World& world, ObjectHandle level) noexcept {
    const Vec3d none(-1.0, -1.0, -1.0);
    auto read = world.With<Level>(level, [&](Level& value) noexcept {
        if (value.Placements().IsEmpty()) {
            return none;
        }

        const PrefabPlacement* placement = value.Placements()[0].Get<PrefabPlacement>();
        return placement != nullptr ? placement->transform.translation : none;
    });
    return read ? read.Value() : none;
}

usize PlacementCount(World& world, ObjectHandle level) noexcept {
    auto count =
        world.With<Level>(level, [](Level& value) noexcept { return value.Placements().Size(); });
    return count ? count.Value() : 0;
}

} // namespace

// 복사: 새 추적 열쇠·파생 Entity ID, 같은 Level, 옮긴 transform, override(part 값·추가 노드) 유지.
// 입력은 저장 길과 같다 — 편집 세션 fill을 부르고 추가 노드가 세션 표의 NodeGuid를 받는다. 빈 Guid
// InvalidArgument, 같은 Guid AlreadyExists(인스턴스 수 그대로, issues는 들어올 때 크기). 저장하면
// 배치 기록 둘이다.
TEST(PrefabPlacement_EditorCopyReissuesInstance) {
    PlacementScene scene("prefab-placement-copy");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(31));
    // 편집 세션 fill이 있는 sync로 바꾼다(배치 서비스의 sync 몫은 하나다).
    uint32 fills = 0;
    side.sync.Reset();
    PrefabPlacementInputs inputs;
    inputs.fill = &SessionFill;
    inputs.user = &fills;
    auto session = PrefabPlacementSync::Create(scene.env.allocator, *side.placements, inputs);
    REQUIRE(session);
    side.sync = Move(session.Value());
    REQUIRE(side.Open());
    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const ObjectHandle actor = side.ActorOf(placed.Value());
    REQUIRE(!actor.IsNull());
    REQUIRE(SetPartSetting(*side.world, actor, ChangedSetting));
    auto extra = side.world->AddComponent<SaveComponent>(actor);
    REQUIRE(extra);

    auto copy =
        DuplicatePrefabPlacement(*side.sync, placed.Value(), ThirdInstance, At(0.0, SecondY, 0.0));
    REQUIRE(copy);
    CHECK(fills == 1);
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(copy.Value());
    REQUIRE(record != nullptr);
    CHECK(record->instanceGuid == ThirdInstance);
    CHECK(record->level == side.level);
    CHECK(record->transform.translation == Vec3d(0.0, SecondY, 0.0));
    REQUIRE(!record->actors.IsEmpty());
    const ObjectHandle copied = record->actors[0];
    REQUIRE(record->added.Size() == 1);
    CHECK(record->added[0].node == SessionNode && !record->added[0].handle.IsNull());
    CHECK(side.world->GetEntityId(copied) != side.world->GetEntityId(actor));
    CHECK(EntitiesDerivedFrom(side, copy.Value(), ThirdInstance));
    CHECK(PartSetting(*side.world, copied) == ChangedSetting);
    CHECK(side.prefabs->FindInstance(side.prefabs->FindInstanceByGuid(ThirdInstance)) != nullptr);

    auto empty = DuplicatePrefabPlacement(*side.sync, placed.Value(), Guid{}, At(0.0, 0.0, 0.0));
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    Array<PrefabOverrideIssue> issues(scene.env.allocator);
    REQUIRE(issues.TryPushBack(PrefabOverrideIssue{}));
    auto same = DuplicatePrefabPlacement(*side.sync, placed.Value(), FirstInstance,
                                         At(0.0, 0.0, 0.0), &issues);
    CHECK(!same && same.Error() == ErrorCode::AlreadyExists);
    CHECK(issues.Size() == 1);
    // 빈 Guid는 fill 전에 거부하고, 같은 Guid 복사는 fill을 거친 뒤 spawn에서 실패한다.
    CHECK(fills == 2);
    CHECK(side.prefabs->InstanceCount() == 2);

    REQUIRE(side.Save());
    CHECK(PlacementCount(*side.world, side.level) == 2);
}

// 놓은 뒤 prefab이 바뀌어도 사본은 원본과 같은 모양이다(Docs/Design/Prefab/
// 41-Pf10dDuplicate.ko.md 16.45.20절). 새로 놓은 것만 새 모양이다.
TEST(PrefabPlacement_CopyKeepsTheSourceArchetype) {
    PlacementScene scene("prefab-placement-copy-archetype");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(33));
    REQUIRE(side.Open());
    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const int32 before = PartSetting(*side.world, side.ActorOf(placed.Value()));
    REQUIRE(before != ChangedSetting);
    REQUIRE(SetPartSetting(*scene.author, scene.authored, ChangedSetting));
    REQUIRE(scene.SaveAuthored());

    auto fresh = side.Place(SecondInstance, At(0.0, 0.0, 0.0));
    REQUIRE(fresh);
    CHECK(PartSetting(*side.world, side.ActorOf(fresh.Value())) == ChangedSetting);
    auto copy =
        DuplicatePrefabPlacement(*side.sync, placed.Value(), ThirdInstance, At(0.0, SecondY, 0.0));
    REQUIRE(copy);
    CHECK(PartSetting(*side.world, side.ActorOf(copy.Value())) == before);
    const PrefabInstanceRecord* source = side.prefabs->FindInstance(placed.Value());
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(copy.Value());
    REQUIRE(source != nullptr && record != nullptr);
    CHECK(record->archetype.Get() == source->archetype.Get());
    CHECK(record->resolvedRevision == source->resolvedRevision);
    // 값이 같으므로 override가 생기지 않는다.
    CHECK(record->overrides.values.IsEmpty());
}

// 뜨기와 놓기를 나누면 뜨는 동안 World가 그대로이고, 원본과 사본의 객체가 주소로 짝지어진다.
TEST(PrefabPlacement_CopyPairsEveryObject) {
    PlacementScene scene("prefab-placement-copy-pairs");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(35));
    REQUIRE(side.Open());
    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const ObjectHandle actor = side.ActorOf(placed.Value());
    auto extra = side.world->AddComponent<SaveComponent>(actor);
    REQUIRE(extra);

    PrefabPlacementCopy copy(scene.env.allocator);
    REQUIRE(CapturePrefabPlacementCopy(*side.sync, placed.Value(), ThirdInstance, copy));
    CHECK(side.prefabs->InstanceCount() == 1);
    CHECK(copy.level == side.level);
    CHECK(copy.transform.translation == Vec3d(FirstX, 0.0, 0.0));
    CHECK(copy.placement.instanceGuid == ThirdInstance);
    CHECK(copy.placement.entityFrame.IsEmpty());

    auto made = SpawnPrefabPlacementCopy(*side.placements, copy, At(0.0, SecondY, 0.0));
    REQUIRE(made);
    Array<ObjectReplacement> pairs(scene.env.allocator);
    REQUIRE(AppendPrefabCopyPairs(*side.prefabs, made.Value(), copy, pairs));
    CHECK(pairs.Size() == copy.numbers.Count());
    bool root = false;
    bool added = false;
    for (const ObjectReplacement& pair : pairs) {
        CHECK(pair.from != pair.to);
        root = root || (pair.from == actor && pair.to == side.ActorOf(made.Value()));
        added = added || (pair.from == extra.Value() &&
                          side.world->GetOwningActor(pair.to) == side.ActorOf(made.Value()));
    }

    CHECK(root);
    CHECK(added);
    // 놓기 전에 알려 준 Entity 값이 놓은 사본의 값이다.
    CHECK(!copy.entities.IsEmpty());
    for (const PrefabCopyEntity& entity : copy.entities) {
        CHECK(entity.ids.from == side.world->GetEntityId(entity.actor));
        bool matched = false;
        for (const ObjectReplacement& pair : pairs) {
            matched = matched || (pair.from == entity.actor &&
                                  side.world->GetEntityId(pair.to) == entity.ids.to);
        }

        CHECK(matched);
    }

    auto stale = AppendPrefabCopyPairs(*side.prefabs, PrefabInstanceId{}, copy, pairs);
    CHECK(!stale && stale.Error() == ErrorCode::StaleHandle);
}

// 원형을 줄 때의 거부다. 실패는 World를 바꾸지 않는다.
TEST(PrefabPlacement_SpawnAsRejectsAnotherArchetype) {
    PlacementScene scene("prefab-placement-spawn-as");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(34));
    REQUIRE(side.Open());
    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const PrefabInstanceRecord* source = side.prefabs->FindInstance(placed.Value());
    REQUIRE(source != nullptr);
    const SharedPtr<const PrefabArchetype> archetype = source->archetype;
    PrefabPlacement placement(scene.env.allocator);
    REQUIRE(side.Placement(SecondInstance, PrefabId, At(0.0, 0.0, 0.0), placement));

    auto missing = SpawnPrefabPlacementAs(*side.placements, side.level, placement, {});
    CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument);
    placement.instanceGuid = Guid{};
    auto unnamed = SpawnPrefabPlacementAs(*side.placements, side.level, placement, archetype);
    CHECK(!unnamed && unnamed.Error() == ErrorCode::InvalidArgument);
    placement.instanceGuid = SecondInstance;
    REQUIRE(placement.prefab.TryAssign(FixedId(LevelId), StringView()));
    AssetDiagnostic failure;
    auto other = SpawnPrefabPlacementAs(*side.placements, side.level, placement, archetype, nullptr,
                                        &failure);
    CHECK(!other && other.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.error == ErrorCode::InvalidArgument);
    CHECK(side.prefabs->InstanceCount() == 1);
}

// Tryout 복제 전 sync: 편집 World에서 옮긴 인스턴스를 SyncLevelsForTryout하면 배치 기록이 옮긴
// transform을 담는다. 저장 길로 본문·행을 만들어 Tryout World에 편입하면 추적 열쇠·펼친 Actor
// ID가 편집 World와 같고 transform·weak(행)가 맞다. Tryout World에는 SyncLevelsForTryout이
// InvalidArgument다.
TEST(PrefabPlacement_TryoutKeepsIds) {
    PlacementScene scene("prefab-placement-tryout");
    REQUIRE(scene.ready);
    const Transform moved = At(FirstX, SecondY, 0.0);
    Guid entity;
    {
        EditorSide edit(scene);
        REQUIRE(edit.Start(32));
        REQUIRE(edit.Open());
        auto placed = edit.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        REQUIRE(placed);
        const ObjectHandle actor = edit.ActorOf(placed.Value());
        REQUIRE(!actor.IsNull());
        const ObjectHandle probe = SpawnProbe<SaveActor>(*edit.world, edit.level);
        REQUIRE(!probe.IsNull());
        REQUIRE(edit.world->With<ExpandedReferenceProbe>(
            probe, [&](ExpandedReferenceProbe& value) noexcept {
                value.single = WeakObjectRef<Object>(actor);
            }));
        REQUIRE(edit.Save());
        CHECK(FirstPlacementTranslation(*edit.world, edit.level) == Vec3d(FirstX, 0.0, 0.0));

        REQUIRE(SetPrefabInstanceTransform(*edit.prefabs, placed.Value(), moved));
        // 옮기기는 기록을 바꾸지 않는다 — 바꾸는 것은 SyncLevelsForTryout이다.
        CHECK(FirstPlacementTranslation(*edit.world, edit.level) == Vec3d(FirstX, 0.0, 0.0));
        REQUIRE(SyncLevelsForTryout(*edit.world));
        CHECK(FirstPlacementTranslation(*edit.world, edit.level) == moved.translation);
        entity = edit.world->GetEntityId(actor);
        // 모의 복제: 저장 길이 본문과 펼친 노드 참조 행을 만든다(ST10은 Level 복제로 같은 일을
        // 한다).
        REQUIRE(edit.Save());
    }

    EditorSide tryout(scene);
    REQUIRE(tryout.Start(33, false, WorldKind::Tryout));
    auto opened = tryout.Open();
    REQUIRE(opened);
    CHECK(opened.Value().failedPlacements == 0 && opened.Value().orphanedReferences == 0);
    const PrefabInstanceId id = tryout.prefabs->FindInstanceByGuid(FirstInstance);
    const PrefabInstanceRecord* record = tryout.prefabs->FindInstance(id);
    REQUIRE(record != nullptr && !record->actors.IsEmpty());
    CHECK(record->transform.translation == moved.translation);
    const ObjectHandle actor = record->actors[0];
    CHECK(tryout.world->GetEntityId(actor) == entity);
    const ObjectHandle probe = FindProbe(*tryout.world, tryout.level);
    REQUIRE(!probe.IsNull());
    CHECK(ReadProbe(*tryout.world, probe).single == actor);
    CHECK(ErrorOf(SyncLevelsForTryout(*tryout.world)) == ErrorCode::InvalidArgument);
}

// Tryout 복제 전 sync의 정리: 파괴 대기 Actor를 남긴 채 부르면 Settle 뒤 성공하고 World가
// settled다. 배치 기록은 옮긴 transform이다.
TEST(PrefabPlacement_TryoutSyncSettlesFirst) {
    PlacementScene scene("prefab-placement-tryout-settle");
    REQUIRE(scene.ready);
    EditorSide edit(scene);
    REQUIRE(edit.Start(36));
    REQUIRE(edit.Open());
    auto placed = edit.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    SpawnParams params;
    params.level = edit.level;
    auto doomed = edit.world->SpawnActor<SaveActor>(params);
    REQUIRE(doomed);
    REQUIRE(edit.world->DestroyActor(doomed.Value()));
    REQUIRE(!edit.world->IsSettled());
    REQUIRE(SetPrefabInstanceTransform(*edit.prefabs, placed.Value(), At(0.0, SecondY, 0.0)));

    REQUIRE(SyncLevelsForTryout(*edit.world));
    CHECK(edit.world->IsSettled());
    CHECK(PlacementCount(*edit.world, edit.level) == 1);
    CHECK(FirstPlacementTranslation(*edit.world, edit.level) == Vec3d(0.0, SecondY, 0.0));
}

// 편집 World 게임 hook 없음: hook 계수 Component가 든 prefab의 배치를 편집 World로 연 레벨에서
// 펼치면 등록 1·게임 hook 0이고, Tick 뒤에도 0이며 배치를 다시 펼치지 않는다(인스턴스 수·등록 수
// 그대로). 펼친 노드에 Runtime 출처 Component가 없다. 양성 대조: 같은 레벨을 Tryout World로 열어
// BeginPlay·Tick하면 게임 hook 계수가 오른다.
TEST(EditWorld_NoGameHooksRun) {
    PlacementScene scene("prefab-placement-edit-hooks");
    REQUIRE(scene.ready);
    // 원형 Actor에 더한 Component는 NodeGuid 공급이 필요하다(Actor·선언 subobject가 아닌 노드).
    REQUIRE(scene.author->AddComponent<PrefabLifecycleComponent>(scene.authored));
    {
        const ObjectHandle roots[] = {scene.authored};
        PrefabNodeGuids guids;
        guids.nodeGuid = &LifecycleNodeGuid;
        REQUIRE(SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                           MakePrefabBodySaveInput(roots, guids), FixedId(PrefabId)));
    }
    {
        EditorSide edit(scene);
        REQUIRE(edit.Start(34));
        REQUIRE(edit.Open());
        REQUIRE(edit.Place(FirstInstance, At(FirstX, 0.0, 0.0)));
        REQUIRE(edit.Save());
    }

    PrefabLifecycleComponent::ResetCounts();
    EditorSide edit(scene);
    REQUIRE(edit.Start(35));
    auto opened = edit.Open();
    REQUIRE(opened);
    CHECK(opened.Value().failedPlacements == 0);
    CHECK(edit.prefabs->InstanceCount() == 1);
    const auto none = [](const world_fixture::PrefabLifecycleCounts& counts) noexcept {
        return counts.awake == 0 && counts.enabled == 0 && counts.started == 0 &&
               counts.ticked == 0;
    };
    CHECK(PrefabLifecycleComponent::Counts().registered == 1);
    CHECK(none(PrefabLifecycleComponent::Counts()));

    REQUIRE(edit.world->Tick(FrameSeconds));
    REQUIRE(edit.world->Tick(FrameSeconds));
    CHECK(PrefabLifecycleComponent::Counts().registered == 1);
    CHECK(none(PrefabLifecycleComponent::Counts()));
    CHECK(edit.prefabs->InstanceCount() == 1);

    const PrefabInstanceRecord* record =
        edit.prefabs->FindInstance(edit.prefabs->FindInstanceByGuid(FirstInstance));
    REQUIRE(record != nullptr);
    usize components = 0;
    for (const ObjectHandle actor : record->actors) {
        Array<ObjectHandle> owned(scene.env.allocator);
        REQUIRE(edit.world->With<Actor>(actor, [&](Actor& value) noexcept {
            return owned.TryAppend(value.Components()).IsOk();
        }));
        for (const ObjectHandle component : owned) {
            auto origin = edit.world->Objects().GetOrigin(edit.world->Access(), component);
            REQUIRE(origin);
            CHECK(origin.Value() != ObjectOrigin::Runtime);
            ++components;
        }
    }

    CHECK(components != 0);

    PrefabLifecycleComponent::ResetCounts();
    EditorSide tryout(scene);
    REQUIRE(tryout.Start(37, false, WorldKind::Tryout));
    REQUIRE(tryout.Open());
    CHECK(tryout.prefabs->InstanceCount() == 1);
    REQUIRE(tryout.world->BeginPlay());
    REQUIRE(tryout.world->Tick(FrameSeconds));
    REQUIRE(tryout.world->Tick(FrameSeconds));
    const world_fixture::PrefabLifecycleCounts played = PrefabLifecycleComponent::Counts();
    CHECK(played.registered == 1);
    CHECK(played.awake == 1 && played.enabled == 1 && played.started == 1);
    CHECK(played.ticked != 0);
}

} // namespace rocks::prefab_placement_copy_tests_file
