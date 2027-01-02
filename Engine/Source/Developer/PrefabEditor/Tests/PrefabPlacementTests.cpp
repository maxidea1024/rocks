#include "PrefabPlacementTestScene.h"
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabSpawn.h>

// 편집기 레벨 배치 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e2): 레벨에 놓은
// 추적 프리팹 인스턴스는 저장 때 배치 기록(PrefabPlacement)으로 남고 펼친 Actor는 본문에 들지
// 않는다. 다시 열면 같은 파생 Entity ID·앵커·override 값으로 펼친다. 부착 부모 인스턴스·펼친 노드
// weak 참조는 저장 거부, revision이 바뀐 배치는 Warning 뒤 지금 원형으로, 원형 공급 실패 배치는
// 건너뛰어 보관한다(저장이 원래 byte 그대로 다시 낸다 — 16.6a절). 편집 undo 짝(Capture → 파괴 →
// Settle → SpawnPrefabPlacement)과 hook 소유 규칙도 본다. 직접 배치 Actor의 weak가 펼친 노드를
// 가리키면 행으로 저장하고 열 때 되살린다(14.8절 PF5f2 — 담을 수 없는 자리는 거부).

namespace rocks::prefab_placement_tests_file {

using namespace prefab_placement_test;

namespace {

// 시험 sync 몫이다(sync 몫 안 SetSync 결과·실패 주입).
struct SyncProbe {
    uint32 calls = 0;
    ErrorCode setInside = ErrorCode::None;
    ErrorCode createInside = ErrorCode::None;
    ErrorCode fail = ErrorCode::None;
};

Result<void> ProbeSync(PrefabLevelPlacements& placements, ObjectHandle, LevelPlacementSyncPurpose,
                       Array<InstancedStruct<>>&, void* user) noexcept {
    SyncProbe& probe = *static_cast<SyncProbe*>(user);
    ++probe.calls;
    PrefabPlacementSyncHook again;
    again.sync = &ProbeSync;
    again.user = user;
    probe.setInside = ErrorOf(placements.SetSync(again));
    // sync 몫 안 Create는 Busy이고 실패 경로의 소멸은 남의 몫을 지우지 않는다(Fatal 없음).
    auto created = PrefabPlacementSync::Create(placements.GetAllocator(), placements);
    probe.createInside = created ? ErrorCode::None : created.Error();
    if (probe.fail != ErrorCode::None) {
        return Result<void>::Failure(probe.fail);
    }

    return Result<void>::Success();
}

bool SameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

template <class T>
Guid FieldOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

// 편집 세션 입력이다(fill이 guids를 세션 표로 바꾸고 명시 override를 준다).
struct SessionInputs {
    PrefabExplicitOverrides* explicitOverrides = nullptr;
    uint32 fills = 0;
    uint32 lookups = 0;
};

Result<Guid> SessionGuid(ObjectHandle, void* user) noexcept {
    ++static_cast<SessionInputs*>(user)->lookups;
    return Result<Guid>::Success(SessionNode);
}

Result<void> FillSession(PrefabInstanceId, const PrefabInstanceRecord&,
                         PrefabPlacementCaptureInput& input, void* user) noexcept {
    SessionInputs& session = *static_cast<SessionInputs*>(user);
    ++session.fills;
    input.guids.nodeGuid = &SessionGuid;
    input.guids.user = user;
    input.explicitOverrides = session.explicitOverrides;
    return Result<void>::Success();
}

usize PlacementCount(World& world, ObjectHandle level) noexcept {
    auto count =
        world.With<Level>(level, [](Level& value) noexcept { return value.Placements().Size(); });
    return count ? count.Value() : 0;
}

} // namespace

// 저장은 펼친 Actor 없이 배치 기록(instanceGuid 순·override·세션 추가 노드)을 남기고 같은 상태면
// 같은 본문이다. 새 편집 World로 열면 같은 파생 Entity ID·앵커·override 값·추가 노드 NodeGuid로
// 펼친다.
TEST(PrefabPlacement_LevelSaveRoundTrip) {
    PlacementScene scene("prefab-placement-roundtrip");
    REQUIRE(scene.ready);
    Guid firstEntity;
    Guid extraNode;
    Array<uint8> once(scene.env.allocator);
    {
        EditorSide side(scene);
        REQUIRE(side.Start(2));
        auto opened = side.Open();
        REQUIRE(opened);
        CHECK(!opened.Value().readOnly);
        // 뒤 Guid를 먼저 놓아도 저장 순서는 instanceGuid 순이다.
        auto second = side.Place(SecondInstance, At(0.0, SecondY, 0.0));
        REQUIRE(second);
        auto first = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        REQUIRE(first);
        const ObjectHandle actor = side.ActorOf(first.Value());
        REQUIRE(!actor.IsNull());
        REQUIRE(SetPartSetting(*side.world, actor, ChangedSetting));
        auto extra = side.world->AddComponent<SaveComponent>(actor);
        REQUIRE(extra);
        auto node = side.sync->NodeGuid(extra.Value());
        REQUIRE(node);
        extraNode = node.Value();
        firstEntity = EntityOf(*side.world, actor);
        REQUIRE(side.Save());

        const ContentHash revision = side.Revision();
        auto shape = side.world->With<Level>(side.level, [&](Level& value) noexcept {
            if (value.Actors().Size() != 1 || value.Placements().Size() != 2) {
                return false;
            }

            const PrefabPlacement* a = value.Placements()[0].Get<PrefabPlacement>();
            const PrefabPlacement* b = value.Placements()[1].Get<PrefabPlacement>();
            return a != nullptr && b != nullptr && a->instanceGuid == FirstInstance &&
                   b->instanceGuid == SecondInstance && a->prefab.asset == FixedId(PrefabId) &&
                   a->transform.translation == Vec3d(FirstX, 0.0, 0.0) &&
                   !a->overrides.values.IsEmpty() && a->overrides.added.Size() == 1 &&
                   b->overrides.values.IsEmpty() && b->overrides.added.IsEmpty() &&
                   a->baseRevision == revision;
        });
        REQUIRE(shape);
        CHECK(shape.Value());

        // 같은 상태로 다시 저장하면 같은 본문이다(결정성).
        REQUIRE(scene.Body(once));
        REQUIRE(side.Save());
        Array<uint8> twice(scene.env.allocator);
        REQUIRE(scene.Body(twice));
        CHECK(SameBytes(once, twice));
        CHECK(side.placements->Stats().spawned == 2);
    }

    {
        EditorSide side(scene);
        REQUIRE(side.Start(3));
        auto opened = side.Open();
        REQUIRE(opened);
        CHECK(opened.Value().failedPlacements == 0 && !opened.Value().readOnly);
        CHECK(side.prefabs->InstanceCount() == 2);
        CHECK(side.placements->Stats().spawned == 2);
        CHECK(side.placements->Stats().revisionChanged == 0);
        const PrefabInstanceId first = side.prefabs->FindInstanceByGuid(FirstInstance);
        const PrefabInstanceRecord* record = side.prefabs->FindInstance(first);
        REQUIRE(record != nullptr);
        CHECK(record->transform.translation == Vec3d(FirstX, 0.0, 0.0));
        REQUIRE(!record->actors.IsEmpty());
        const ObjectHandle actor = record->actors[0];
        CHECK(EntityOf(*side.world, actor) == firstEntity);
        CHECK(PartSetting(*side.world, actor) == ChangedSetting);
        REQUIRE(record->added.Size() == 1);
        CHECK(record->added[0].node == extraNode && !record->added[0].handle.IsNull());
        auto anchor = side.world->GetComponentAnchor(RootOf(*side.world, actor));
        REQUIRE(anchor);
        CHECK(anchor.Value().translation == Vec3d(FirstX, 0.0, 0.0));
        // 열린 레벨의 영속 actors에도 펼친 Actor가 없다.
        auto persistent = side.world->With<Level>(
            side.level, [](Level& value) noexcept { return value.Actors().Size(); });
        REQUIRE(persistent);
        CHECK(persistent.Value() == 1);
        // 다시 연 레벨을 그대로 저장하면 첫 본문과 같다(추가 노드 NodeGuid는 record.added에서
        // 온다).
        REQUIRE(side.Save());
        Array<uint8> reopened(scene.env.allocator);
        REQUIRE(scene.Body(reopened));
        CHECK(SameBytes(once, reopened));
    }
}

namespace {

constexpr Guid FrameHead{0x4652414d45480000ull, 1};
constexpr Guid FrameTail{0x4652414d45540000ull, 2};

} // namespace

// 파생 틀 있는 배치(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O2·O4): spawn Entity는 틀로
// 계산하고 record·capture·저장 기록이 틀을 지닌다. 다시 열면 같은 Entity로 펼친다.
TEST(PrefabPlacement_FramedPlacementRoundTrip) {
    PlacementScene scene("prefab-placement-framed");
    REQUIRE(scene.ready);
    const Guid frame[] = {FrameHead, FrameTail};
    const Span<const Guid> frameView(frame, 2);
    Guid entity;
    {
        EditorSide side(scene);
        REQUIRE(side.Start(11));
        REQUIRE(side.Open());
        PrefabPlacement placement(scene.env.allocator);
        REQUIRE(side.Placement(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0), placement));
        REQUIRE(placement.entityFrame.TryAppend(frameView));
        auto placed = SpawnPrefabPlacement(*side.placements, side.level, placement);
        REQUIRE(placed);
        const PrefabInstanceRecord* record = side.prefabs->FindInstance(placed.Value());
        REQUIRE(record != nullptr && record->archetype.Get() != nullptr);
        CHECK(SamePrefabInstancePath(record->entityFrame.View(), frameView));
        const ObjectHandle actor = side.ActorOf(placed.Value());
        REQUIRE(!actor.IsNull());
        entity = EntityOf(*side.world, actor);
        CHECK(entity ==
              PrefabInstanceEntity(FirstInstance, frameView, record->archetype->NodeEntity(0)));
        CHECK(entity != DerivePrefabEntityId(FirstInstance, record->archetype->NodeEntity(0)));

        PrefabPlacement captured(scene.env.allocator);
        PrefabPlacementCaptureInput input;
        input.guids = side.sync->Guids();
        REQUIRE(CapturePrefabPlacement(*side.prefabs, placed.Value(), input, captured));
        CHECK(SamePrefabInstancePath(captured.entityFrame.View(), frameView));

        // 편집기 복사는 새 정체성이라 틀을 비운다(O4): 복사본 Entity = Derive(새 Guid, 노드
        // Entity).
        auto copy = DuplicatePrefabPlacement(*side.sync, placed.Value(), SecondInstance,
                                             At(0.0, SecondY, 0.0));
        REQUIRE(copy);
        const PrefabInstanceRecord* copied = side.prefabs->FindInstance(copy.Value());
        REQUIRE(copied != nullptr);
        CHECK(copied->entityFrame.IsEmpty());
        CHECK(EntityOf(*side.world, side.ActorOf(copy.Value())) ==
              DerivePrefabEntityId(SecondInstance, record->archetype->NodeEntity(0)));
        record = side.prefabs->FindInstance(placed.Value());
        REQUIRE(record != nullptr);

        REQUIRE(side.Save());
        auto saved = side.world->With<Level>(side.level, [&](Level& value) noexcept {
            // instanceGuid 순: 원본(FirstInstance) 뒤 복사본(SecondInstance)이다.
            if (value.Placements().Size() != 2) {
                return false;
            }

            const PrefabPlacement* stored = value.Placements()[0].Get<PrefabPlacement>();
            const PrefabPlacement* copied = value.Placements()[1].Get<PrefabPlacement>();
            return stored != nullptr && copied != nullptr &&
                   stored->instanceGuid == FirstInstance &&
                   SamePrefabInstancePath(stored->entityFrame.View(), frameView) &&
                   copied->entityFrame.IsEmpty();
        });
        REQUIRE(saved);
        CHECK(saved.Value());
    }

    {
        EditorSide side(scene);
        REQUIRE(side.Start(12));
        REQUIRE(side.Open());
        const PrefabInstanceId placed = side.prefabs->FindInstanceByGuid(FirstInstance);
        const PrefabInstanceRecord* record = side.prefabs->FindInstance(placed);
        REQUIRE(record != nullptr);
        CHECK(SamePrefabInstancePath(record->entityFrame.View(), frameView));
        const ObjectHandle actor = side.ActorOf(placed);
        REQUIRE(!actor.IsNull());
        CHECK(EntityOf(*side.world, actor) == entity);
    }
}

// 부착 부모가 있는 추적 인스턴스는 배치 기록에 담을 수 없어 저장 실패다. 영속 SceneComponent의
// 부착 부모가 펼친 노드면 행으로 담을 수 없어(부착 구조는 편입이 만든다 — Prefab 14.8절) 저장
// 거부(ExpandedPrefabReference)다.
TEST(PrefabPlacement_SaveRejectsAttachedInstanceAndExpandedWeakReference) {
    PlacementScene scene("prefab-placement-reject");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(4));
    REQUIRE(side.Open());
    SpawnParams params;
    params.level = side.level;
    // 영속 Actor의 SceneComponent가 부착 기준이다.
    auto holder = side.world->SpawnActor<SaveActor>(params);
    REQUIRE(holder);
    auto attachable = side.world->AddComponent<SaveComponent>(holder.Value());
    REQUIRE(attachable);
    const ObjectHandle holderRoot = attachable.Value();
    // 기준선: 영속 Actor만 있는 레벨은 저장된다.
    CHECK(side.Save());

    const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(side.source);
    auto archetype = archetypes.resolve(FixedId(PrefabId), nullptr, archetypes.user);
    REQUIRE(archetype);
    SpawnPrefabParams attached;
    attached.level = side.level;
    attached.instanceGuid = FirstInstance;
    attached.tracked = true;
    attached.attachParent = holderRoot;
    auto spawned = SpawnPrefabArchetype(*side.prefabs, archetype.Value().archetype, attached);
    REQUIRE(spawned);
    CHECK(side.Save().Error() == ErrorCode::InvalidArgument);
    PrefabPlacement captured(scene.env.allocator);
    CHECK(CapturePrefabPlacement(*side.prefabs, spawned.Value().instance, {}, captured).Error() ==
          ErrorCode::InvalidArgument);
    for (const ObjectHandle actor : spawned.Value().actors) {
        REQUIRE(side.world->DestroyActor(actor));
    }

    REQUIRE(side.world->Settle());
    CHECK(side.prefabs->InstanceCount() == 0);
    // 부착 인스턴스를 지우면 다시 저장된다.
    CHECK(side.Save());

    auto placed = side.Place(SecondInstance, At(0.0, 0.0, 0.0));
    REQUIRE(placed);
    const ObjectHandle expandedRoot = RootOf(*side.world, side.ActorOf(placed.Value()));
    REQUIRE(!expandedRoot.IsNull());
    REQUIRE(side.world->With<SceneComponent>(
        holderRoot, [&](SceneComponent& value) noexcept { return value.AttachTo(expandedRoot); }));
    AssetDiagnostic failure;
    CHECK(side.Save(&failure).Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::ExpandedPrefabReference);

    // 부착을 풀면 저장된다.
    REQUIRE(side.world->With<SceneComponent>(
        holderRoot, [](SceneComponent& value) noexcept { return value.Detach(); }));
    CHECK(side.Save());
}

// 저장한 baseRevision과 지금 원형이 다르면 Warning 뒤 지금 원형으로 펼친다. 원형 공급이 실패한
// 배치(없는 prefab·대표 객체가 PrefabAsset이 아닌 에셋 TypeMismatch)는 건너뛰어 보관하고 나머지는
// 펼친다 — 열기는 읽기 전용이 아니다(Prefab 16.6a절).
TEST(PrefabPlacement_OpenWarnsOnRevisionAndSkipsFailedPlacement) {
    PlacementScene scene("prefab-placement-revision");
    REQUIRE(scene.ready);
    {
        // 편집기 sync 없이(원소를 그대로 옮겨 적는다) 배치 기록을 직접 둔다.
        EditorSide side(scene);
        REQUIRE(side.Start(5, false));
        REQUIRE(side.Open());
        Array<InstancedStruct<>> placements(scene.env.allocator);
        const Guid instances[] = {FirstInstance, SecondInstance, ThirdInstance};
        const uint64 assets[] = {PrefabId, MissingPrefabId, LevelId};
        for (usize index = 0; index < 3; ++index) {
            InstancedStruct<> element;
            REQUIRE(element.Emplace<PrefabPlacement>(scene.env.types, scene.env.allocator));
            REQUIRE(side.Placement(instances[index], assets[index], At(FirstX, 0.0, 0.0),
                                   *element.Get<PrefabPlacement>()));
            REQUIRE(placements.TryPushBack(Move(element)));
        }

        REQUIRE(side.world->SetLevelPlacements(side.level, Move(placements)));
        REQUIRE(side.Save());
        CHECK(PlacementCount(*side.world, side.level) == 3);
    }

    REQUIRE(SetPartSetting(*scene.author, scene.authored, RevisedSetting));
    REQUIRE(scene.SaveAuthored());

    EditorSide side(scene);
    REQUIRE(side.Start(6));
    auto opened = side.Open();
    REQUIRE(opened);
    CHECK(opened.Value().failedPlacements == 2 && !opened.Value().readOnly);
    CHECK(side.placements->FailedCount(side.level) == 2);
    CHECK(side.placements->Stats().spawned == 1);
    CHECK(side.placements->Stats().failed == 2);
    CHECK(side.placements->Stats().revisionChanged == 1);
    REQUIRE(side.prefabs->InstanceCount() == 1);
    const ObjectHandle actor = side.ActorOf(side.prefabs->FindInstanceByGuid(FirstInstance));
    REQUIRE(!actor.IsNull());
    CHECK(PartSetting(*side.world, actor) == RevisedSetting);
}

// 편집 undo 짝: Capture → 인스턴스 Actor 파괴 → (Settle 전에는 같은 열쇠 AlreadyExists) → Settle →
// SpawnPrefabPlacement가 같은 파생 Entity ID·값으로 되살린다.
TEST(PrefabPlacement_CaptureDestroySpawnRoundTrip) {
    PlacementScene scene("prefab-placement-undo");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(7));
    REQUIRE(side.Open());
    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const ObjectHandle actor = side.ActorOf(placed.Value());
    REQUIRE(SetPartSetting(*side.world, actor, ChangedSetting));
    const Guid entity = EntityOf(*side.world, actor);

    PrefabPlacement captured(scene.env.allocator);
    PrefabPlacementCaptureInput input;
    input.guids = side.sync->Guids();
    REQUIRE(CapturePrefabPlacement(*side.prefabs, placed.Value(), input, captured));
    CHECK(captured.instanceGuid == FirstInstance);
    CHECK(captured.prefab.asset == FixedId(PrefabId));
    CHECK(!captured.overrides.values.IsEmpty());

    const PrefabInstanceRecord* record = side.prefabs->FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    Array<ObjectHandle> actors(scene.env.allocator);
    REQUIRE(actors.TryAppend(record->actors.View()));
    for (const ObjectHandle each : actors) {
        REQUIRE(side.world->DestroyActor(each));
    }

    CHECK(SpawnPrefabPlacement(*side.placements, side.level, captured).Error() ==
          ErrorCode::AlreadyExists);
    REQUIRE(side.world->Settle());
    CHECK(side.prefabs->InstanceCount() == 0);
    auto restored = SpawnPrefabPlacement(*side.placements, side.level, captured);
    REQUIRE(restored);
    const ObjectHandle again = side.ActorOf(restored.Value());
    CHECK(EntityOf(*side.world, again) == entity);
    CHECK(PartSetting(*side.world, again) == ChangedSetting);
}

#if ROCKS_WITH_EDITOR_DATA

// 배치의 편집기 이름과 폴더(E10)는 저장, 열기, 사본, 펼치지 못한 배치의 보관을 지나도 남고, 루트
// Actor의 값이나 override가 되지 않는다.
TEST(PrefabPlacement_LabelAndFolderTravel) {
    PlacementScene scene("prefab-placement-label");
    REQUIRE(scene.ready);
    const StringView label("North gate");
    const Guid folder{0x464f4c44, 1};
    const auto named = [&](const PrefabWorld& prefabs, PrefabInstanceId id) noexcept {
        const PrefabInstanceRecord* record = prefabs.FindInstance(id);
        return record != nullptr && record->label.View() == label && record->folderId == folder;
    };
    {
        EditorSide side(scene);
        REQUIRE(side.Start(16));
        REQUIRE(side.Open());
        PrefabPlacement placement(scene.env.allocator);
        REQUIRE(side.Placement(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0), placement));
        REQUIRE(placement.label.TryAssign(label));
        placement.folderId = folder;
        auto placed = SpawnPrefabPlacement(*side.placements, side.level, placement);
        REQUIRE(placed);
        CHECK(named(*side.prefabs, placed.Value()));
        auto actorLabel =
            side.world->With<Actor>(side.ActorOf(placed.Value()),
                                    [&](Actor& actor) noexcept { return actor.Label() == label; });
        CHECK(actorLabel && !actorLabel.Value());

        // 사본은 이름과 폴더도 같다.
        auto copy = DuplicatePrefabPlacement(*side.sync, placed.Value(), ThirdInstance,
                                             At(0.0, SecondY, 0.0));
        REQUIRE(copy);
        CHECK(named(*side.prefabs, copy.Value()));

        // 펼치지 못한 배치로 보관했다가 다시 펼친다.
        placement.instanceGuid = SecondInstance;
        REQUIRE(side.placements->KeepPlacement(side.level, placement));
        REQUIRE(side.Save());
        auto remaining = RetryFailedPrefabPlacements(*side.placements, side.level);
        REQUIRE(remaining);
        CHECK(remaining.Value() == 0);
        CHECK(named(*side.prefabs, side.prefabs->FindInstanceByGuid(SecondInstance)));
    }

    EditorSide side(scene);
    REQUIRE(side.Start(17));
    REQUIRE(side.Open());
    REQUIRE(side.prefabs->InstanceCount() == 3);
    for (const Guid& instance : {FirstInstance, SecondInstance, ThirdInstance}) {
        const PrefabInstanceId id = side.prefabs->FindInstanceByGuid(instance);
        CHECK(named(*side.prefabs, id));
        CHECK(side.prefabs->FindInstance(id)->overrides.values.IsEmpty());
    }
}

#endif

// hook 소유 규칙: World 묶음은 서비스 수명 동안 하나(겹쳐 묶기 AlreadyExists), sync 몫 안 SetSync는
// Busy, 실패한 sync는 배치 기록을 그대로 두고, 소멸은 World 종료 뒤에도 묶음을 푼다.
TEST(PrefabPlacement_SyncOwnershipRules) {
    PlacementScene scene("prefab-placement-ownership");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(8, false));
    REQUIRE(side.Open());
    const TypeId type = GeneratedType<PrefabPlacement>::Id();
    LevelPlacementHooks other;
    other.spawn = [](World&, ObjectHandle, Span<const uint32>, void*) noexcept {
        return Result<uint32>::Success(0);
    };
    CHECK(side.world->BindLevelPlacementHooks(type, other).Error() == ErrorCode::AlreadyExists);

    // sync 몫이 없으면 원소를 그대로 옮겨 적는다.
    Array<InstancedStruct<>> placements(scene.env.allocator);
    InstancedStruct<> element;
    REQUIRE(element.Emplace<PrefabPlacement>(scene.env.types, scene.env.allocator));
    REQUIRE(side.Placement(FirstInstance, PrefabId, At(0.0, 0.0, 0.0),
                           *element.Get<PrefabPlacement>()));
    REQUIRE(placements.TryPushBack(Move(element)));
    REQUIRE(side.world->SetLevelPlacements(side.level, Move(placements)));
    REQUIRE(side.world->SyncLevelPlacements(side.level, LevelPlacementSyncPurpose::Save));
    CHECK(PlacementCount(*side.world, side.level) == 1);

    SyncProbe probe;
    PrefabPlacementSyncHook hook;
    hook.sync = &ProbeSync;
    hook.user = &probe;
    CHECK(side.placements->SetSync(PrefabPlacementSyncHook{}).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(side.placements->SetSync(hook));
    // 몫은 하나다: 두 번째 SetSync·Create는 AlreadyExists이고 실패한 Create의 소멸은 몫을 지우지
    // 않는다.
    CHECK(side.placements->SetSync(hook).Error() == ErrorCode::AlreadyExists);
    {
        auto second = PrefabPlacementSync::Create(scene.env.allocator, *side.placements);
        CHECK(!second && second.Error() == ErrorCode::AlreadyExists);
    }

    REQUIRE(side.world->SyncLevelPlacements(side.level, LevelPlacementSyncPurpose::Save));
    CHECK(probe.calls == 1 && probe.setInside == ErrorCode::Busy &&
          probe.createInside == ErrorCode::Busy);
    // 아무것도 내지 않는 sync 몫이라 기록이 비었다.
    CHECK(PlacementCount(*side.world, side.level) == 0);

    probe.fail = ErrorCode::InvalidArgument;
    Array<InstancedStruct<>> again(scene.env.allocator);
    InstancedStruct<> kept;
    REQUIRE(kept.Emplace<PrefabPlacement>(scene.env.types, scene.env.allocator));
    REQUIRE(
        side.Placement(SecondInstance, PrefabId, At(0.0, 0.0, 0.0), *kept.Get<PrefabPlacement>()));
    REQUIRE(again.TryPushBack(Move(kept)));
    REQUIRE(side.world->SetLevelPlacements(side.level, Move(again)));
    CHECK(side.world->SyncLevelPlacements(side.level, LevelPlacementSyncPurpose::Save).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(PlacementCount(*side.world, side.level) == 1);
    side.placements->ClearSync(&probe);

    // 소멸이 묶음을 푼다(다시 묶을 수 있다). World 종료 뒤 소멸도 묶음을 푼다.
    side.placements.Reset();
    REQUIRE(side.world->BindLevelPlacementHooks(type, other));
    REQUIRE(side.world->UnbindLevelPlacementHooks(type));
    auto rebound = PrefabLevelPlacements::Create(scene.env.allocator, *side.prefabs,
                                                 MakePrefabPlacementArchetypes(side.source));
    REQUIRE(rebound);
    side.placements = Move(rebound.Value());
    REQUIRE(side.world->Shutdown());
    side.shutDown = true;
    side.placements.Reset();
    CHECK(side.world->UnbindLevelPlacementHooks(type).Error() == ErrorCode::NotFound);
}

// 편집 세션 입력(fill): guids를 세션 표로 바꾸면 추가 노드 NodeGuid가 세션 값이고, 명시 override는
// 원형과 같은 값이어도 배치 기록에 남는다.
TEST(PrefabPlacement_SyncFillSessionInputs) {
    PlacementScene scene("prefab-placement-fill");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(9, false));
    REQUIRE(side.Open());
    PrefabExplicitOverrides explicitOverrides(scene.env.allocator);
    SessionInputs session;
    session.explicitOverrides = &explicitOverrides;
    PrefabPlacementInputs inputs;
    inputs.fill = &FillSession;
    inputs.user = &session;
    auto synced = PrefabPlacementSync::Create(scene.env.allocator, *side.placements, inputs);
    REQUIRE(synced);
    side.sync = Move(synced.Value());

    auto placed = side.Place(FirstInstance, At(0.0, 0.0, 0.0));
    REQUIRE(placed);
    const ObjectHandle actor = side.ActorOf(placed.Value());
    REQUIRE(side.world->AddComponent<SaveComponent>(actor));
    auto part = side.world->With<SubobjectActor>(
        actor, [](SubobjectActor& owner) noexcept { return owner.Part(); });
    REQUIRE(part);
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    Guid partNode;
    for (usize index = 0; index < record->nodes.Size(); ++index) {
        if (record->nodes[index] == part.Value()) {
            partNode = record->archetype->NodeInfo()[index].node;
        }
    }

    REQUIRE(partNode != Guid{});
    auto lease = [&]() noexcept {
        ObjectAccessScope scope(side.world->Access());
        return side.world->Objects().AcquireType(side.world->Access(), part.Value());
    }();
    REQUIRE(lease);
    const Guid settingField = FieldOf<SubobjectSceneComponent>("setting");
    REQUIRE(settingField != Guid{});
    const PathStep steps[] = {{settingField}};
    REQUIRE(explicitOverrides.Add(PrefabNodeRef(partNode), lease.Value(), steps));
    REQUIRE(side.Save());
    CHECK(session.fills == 1 && session.lookups != 0);

    auto shape = side.world->With<Level>(side.level, [&](Level& value) noexcept {
        if (value.Placements().Size() != 1) {
            return false;
        }

        const PrefabPlacement* placement = value.Placements()[0].Get<PrefabPlacement>();
        if (placement == nullptr || placement->overrides.values.IsEmpty() ||
            placement->overrides.added.Size() != 1) {
            return false;
        }

        bool found = false;
        for (const PrefabNodeAddress& address : placement->overrides.addresses) {
            found = found || address.node == SessionNode;
        }

        return found;
    });
    REQUIRE(shape);
    CHECK(shape.Value());
}

// 편집기 sync는 전부 아니면 무다: 앞 인스턴스를 기록한 뒤 두 번째(부착 부모 있음)가 실패하면 저장
// 실패이고 Level 배치 기록은 앞 저장 그대로다.
TEST(PrefabPlacement_SyncAllOrNothing) {
    PlacementScene scene("prefab-placement-atomic");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(10));
    REQUIRE(side.Open());
    auto first = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(first);
    REQUIRE(side.Save());
    REQUIRE(PlacementCount(*side.world, side.level) == 1);

    SpawnParams params;
    params.level = side.level;
    auto holder = side.world->SpawnActor<SaveActor>(params);
    REQUIRE(holder);
    auto attachable = side.world->AddComponent<SaveComponent>(holder.Value());
    REQUIRE(attachable);
    // 앞 인스턴스를 바꾼다(sync가 성공했다면 기록됐을 값).
    REQUIRE(SetPartSetting(*side.world, side.ActorOf(first.Value()), ChangedSetting));
    const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(side.source);
    auto archetype = archetypes.resolve(FixedId(PrefabId), nullptr, archetypes.user);
    REQUIRE(archetype);
    SpawnPrefabParams attached;
    attached.level = side.level;
    attached.instanceGuid = SecondInstance;
    attached.tracked = true;
    attached.attachParent = attachable.Value();
    REQUIRE(SpawnPrefabArchetype(*side.prefabs, archetype.Value().archetype, attached));
    // 편집기 sync 자체: 앞 원소가 든 out에 앞 인스턴스를 기록한 뒤 두 번째가 실패해도 out은
    // 그대로다.
    Array<InstancedStruct<>> preview(scene.env.allocator);
    InstancedStruct<> earlier;
    REQUIRE(earlier.Emplace<PrefabPlacement>(scene.env.types, scene.env.allocator));
    earlier.Get<PrefabPlacement>()->instanceGuid = ThirdInstance;
    REQUIRE(preview.TryPushBack(Move(earlier)));
    CHECK(side.sync->Collect(side.level, LevelPlacementSyncPurpose::Save, preview).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(preview.Size() == 1);
    CHECK(preview[0].Get<PrefabPlacement>()->instanceGuid == ThirdInstance);
    CHECK(side.Save().Error() == ErrorCode::InvalidArgument);

    auto kept = side.world->With<Level>(side.level, [](Level& value) noexcept {
        if (value.Placements().Size() != 1) {
            return false;
        }

        const PrefabPlacement* placement = value.Placements()[0].Get<PrefabPlacement>();
        return placement != nullptr && placement->instanceGuid == FirstInstance &&
               placement->overrides.values.IsEmpty();
    });
    REQUIRE(kept);
    CHECK(kept.Value());
}

// 편집기 원형 공급은 닫힌 prefab 패키지를 연다. 레벨 열기는 저장된 배치의 prefab(Hard 의존)을 함께
// 열므로 이 길은 아직 레벨이 참조하지 않는 prefab의 배치(편집 undo·새 배치)에서 탄다. 저장한
// revision이 없는 기록은 Warning 뒤 지금 원형으로 펼친다.
TEST(PrefabPlacement_SpawnOpensClosedPrefab) {
    PlacementScene scene("prefab-placement-closed");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(11));
    REQUIRE(side.Open());
    REQUIRE(scene.set->Close(FixedId(PrefabId)));
    CHECK(scene.set->Find(FixedId(PrefabId)) == nullptr);
    PrefabPlacement placement(scene.env.allocator);
    placement.instanceGuid = FirstInstance;
    placement.transform = At(FirstX, 0.0, 0.0);
    REQUIRE(placement.prefab.TryAssign(FixedId(PrefabId), StringView()));
    auto spawned = SpawnPrefabPlacement(*side.placements, side.level, placement);
    REQUIRE(spawned);
    CHECK(scene.set->Find(FixedId(PrefabId)) != nullptr);
    CHECK(side.prefabs->InstanceCount() == 1);
    CHECK(side.placements->Stats().revisionChanged == 1);
    // 다시 연 prefab으로 저장한다(레벨이 이제 prefab을 참조한다 — 닫기는 ReferencedBy·Busy).
    REQUIRE(side.Save());
    CHECK(scene.set->Close(FixedId(PrefabId)).Error() == ErrorCode::Busy);

    // 진단: 대표 객체가 PrefabAsset이 아니면 TypeMismatch 진단, 진단 없는 실패(빈 instanceGuid)도
    // error·asset을 채우고 앞 진단을 남기지 않는다.
    PrefabPlacement wrong(scene.env.allocator);
    wrong.instanceGuid = SecondInstance;
    REQUIRE(wrong.prefab.TryAssign(FixedId(LevelId), StringView()));
    AssetDiagnostic failure;
    CHECK(SpawnPrefabPlacement(*side.placements, side.level, wrong, nullptr, &failure).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(failure.code == AssetDiagnosticCode::TypeMismatch && failure.asset == FixedId(LevelId));
    wrong.instanceGuid = Guid{};
    CHECK(SpawnPrefabPlacement(*side.placements, side.level, wrong, nullptr, &failure).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::None &&
          failure.error == ErrorCode::InvalidArgument && failure.asset == FixedId(LevelId));
}

// 펼친 노드 참조 행 왕복(14.8절 PF5f2): 직접 배치 Actor의 probe가 펼친 Actor·그 part를 가리킨 채
// 저장이 성공하고 저장 뒤 Level 행은 빈다(편집 값 그대로). 새 편집 World로 열면 고아 없이 새 펼친
// 객체를 가리키고 행이 비며, 그대로 다시 저장한 본문이 같다. 배치 hook 없는 편집 World로 열면 배치
// 실패 1·고아 2이고 두 자리가 null이지만, 행을 보관하므로 고칠 수 있고 저장한 본문도 같다.
TEST(PrefabPlacement_ExpandedReferencesRoundTrip) {
    PlacementScene scene("prefab-placement-expanded-refs");
    REQUIRE(scene.ready);
    Array<uint8> once(scene.env.allocator);
    {
        EditorSide side(scene);
        REQUIRE(side.Start(12));
        REQUIRE(side.Open());
        auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        REQUIRE(placed);
        const ObjectHandle actor = side.ActorOf(placed.Value());
        const ObjectHandle part = PartOf(*side.world, actor);
        REQUIRE(!actor.IsNull() && !part.IsNull());
        const ObjectHandle probe = SpawnProbe<SaveActor>(*side.world, side.level);
        REQUIRE(!probe.IsNull());
        REQUIRE(side.world->With<ExpandedReferenceProbe>(
            probe, [&](ExpandedReferenceProbe& value) noexcept {
                value.single = WeakObjectRef<Object>(actor);
                value.link.target = WeakObjectRef<Object>(part);
            }));
        REQUIRE(side.Save());
        CHECK(RowCount(*side.world, side.level) == 0);
        const ProbeView kept = ReadProbe(*side.world, probe);
        CHECK(kept.single == actor && kept.link == part);
        REQUIRE(scene.Body(once));
    }

    {
        EditorSide side(scene);
        REQUIRE(side.Start(13));
        auto opened = side.Open();
        REQUIRE(opened);
        CHECK(opened.Value().failedPlacements == 0 && opened.Value().orphanedReferences == 0 &&
              !opened.Value().readOnly);
        const ObjectHandle actor = side.ActorOf(side.prefabs->FindInstanceByGuid(FirstInstance));
        REQUIRE(!actor.IsNull());
        const ObjectHandle probe = FindProbe(*side.world, side.level);
        REQUIRE(!probe.IsNull());
        const ProbeView restored = ReadProbe(*side.world, probe);
        CHECK(restored.single == actor);
        CHECK(restored.link == PartOf(*side.world, actor));
        CHECK(RowCount(*side.world, side.level) == 0);
        REQUIRE(side.Save());
        Array<uint8> again(scene.env.allocator);
        REQUIRE(scene.Body(again));
        CHECK(SameBytes(once, again));
    }

    // 배치 hook이 없으면 배치를 펼치지 못해 행 둘이 고아다(본문의 weak는 null). World가 행을
    // 보관한다(Prefab 16.45.16절).
    UniquePtr<World> bare = scene.MakeWorld("PlacementBare", 14);
    REQUIRE(bare.Get() != nullptr);
    auto opened = OpenLevel(scene.env.allocator, *scene.set, *bare, FixedId(LevelId));
    REQUIRE(opened);
    CHECK(opened.Value().failedPlacements == 1 && opened.Value().orphanedReferences == 2 &&
          opened.Value().keptReferences == 2 && !opened.Value().readOnly);
    const ObjectHandle probe = FindProbe(*bare, opened.Value().level);
    REQUIRE(!probe.IsNull());
    const ProbeView empty = ReadProbe(*bare, probe);
    CHECK(empty.single.IsNull() && empty.link.IsNull());
    REQUIRE(SaveLevel(scene.env.allocator, *scene.set, scene.lock, *bare, opened.Value().level,
                      FixedId(LevelId)));
    CHECK(bare->Shutdown());

    // 그 파일을 hook이 있는 World로 열면 참조가 모두 이어지고, 저장하면 처음 파일과 같다.
    EditorSide side(scene);
    REQUIRE(side.Start(18));
    auto reopened = side.Open();
    REQUIRE(reopened);
    CHECK(reopened.Value().failedPlacements == 0 && reopened.Value().orphanedReferences == 0);
    const ObjectHandle actor = side.ActorOf(side.prefabs->FindInstanceByGuid(FirstInstance));
    REQUIRE(!actor.IsNull());
    const ObjectHandle joined = FindProbe(*side.world, side.level);
    REQUIRE(!joined.IsNull());
    const ProbeView view = ReadProbe(*side.world, joined);
    CHECK(view.single == actor && view.link == PartOf(*side.world, actor));
    REQUIRE(side.Save());
    Array<uint8> last(scene.env.allocator);
    REQUIRE(scene.Body(last));
    CHECK(SameBytes(once, last));
}

// 담을 수 없는 자리(14.8절 PF5f2): probe의 Map 값이 펼친 Actor를 가리키면 경로로 다시 가리킬 수
// 없어 저장 거부(ExpandedPrefabReference)이고 레벨 본문은 그대로다. 값을 지우면 저장된다.
TEST(PrefabPlacement_SaveRejectsUnaddressableExpandedReference) {
    PlacementScene scene("prefab-placement-unaddressable");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(15));
    REQUIRE(side.Open());
    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const ObjectHandle actor = side.ActorOf(placed.Value());
    REQUIRE(!actor.IsNull());
    const ObjectHandle probe = SpawnProbe<SaveActor>(*side.world, side.level);
    REQUIRE(!probe.IsNull());
    REQUIRE(side.Save());
    Array<uint8> before(scene.env.allocator);
    REQUIRE(scene.Body(before));

    auto keyed = side.world->With<ExpandedReferenceProbe>(
        probe, [&](ExpandedReferenceProbe& value) noexcept {
            return value.keyed.Insert(1, WeakObjectRef<Object>(actor)).IsOk();
        });
    REQUIRE(keyed && keyed.Value());
    AssetDiagnostic failure;
    CHECK(side.Save(&failure).Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::ExpandedPrefabReference);
    Array<uint8> after(scene.env.allocator);
    REQUIRE(scene.Body(after));
    CHECK(SameBytes(before, after));

    REQUIRE(side.world->With<ExpandedReferenceProbe>(
        probe, [](ExpandedReferenceProbe& value) noexcept { value.keyed.Clear(); }));
    CHECK(side.Save());
}

} // namespace rocks::prefab_placement_tests_file
