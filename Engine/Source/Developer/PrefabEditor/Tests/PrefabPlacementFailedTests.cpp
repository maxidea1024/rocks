#include "PrefabPlacementTestScene.h"

// spawn에 실패한 레벨 배치 보존 시험이다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.6a절
// PF7a0): 열 때 펼치지 못한 배치는 보관돼 레벨이 읽기 전용이 아니고, 저장 sync가 원래 byte 그대로
// 다시 낸다(추적 기록과 instanceGuid 순으로 섞어). prefab을 만든 뒤 다시 시도하면 추적 인스턴스가
// 되고 보관에서 빠진다. 없어진 Level은 보관에서 지운다.

namespace rocks::prefab_placement_failed_tests_file {

using namespace prefab_placement_test;

namespace {

// 늦게 만드는 prefab 경로다(MissingPrefabId로 만든다).
constexpr const char* LatePrefabPath = "/Game/Prefabs/Late";
constexpr double ThirdZ = 300.0;
// 끝까지 만들지 않는 prefab id다.
constexpr uint64 NeverPrefabId = 5709;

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

// sync 없는 편집 World로 배치 기록을 그대로 쓰고 저장한다(원소 순서 그대로 — 펼치지 않는다).
bool WritePlacements(PlacementScene& scene, uint64 salt, Span<const Guid> instances,
                     Span<const uint64> assets, Span<const Transform> at) noexcept {
    EditorSide side(scene);
    if (!side.Start(salt, false) || !side.Open()) {
        return false;
    }

    Array<InstancedStruct<>> placements(scene.env.allocator);
    for (usize index = 0; index < instances.Size(); ++index) {
        InstancedStruct<> element;
        if (!element.Emplace<PrefabPlacement>(scene.env.types, scene.env.allocator) ||
            !side.Placement(instances[index], assets[index], at[index],
                            *element.Get<PrefabPlacement>()) ||
            !placements.TryPushBack(Move(element))) {
            return false;
        }
    }

    return side.world->SetLevelPlacements(side.level, Move(placements)).IsOk() &&
           side.Save().IsOk();
}

// level 배치 원소의 instanceGuid·prefab 에셋 목록이다(원소 순서).
struct PlacementRow {
    Guid instance;
    AssetId asset;
};

bool ReadRows(World& world, ObjectHandle level, Array<PlacementRow>& out) noexcept {
    out.Clear();
    auto read = world.With<Level>(level, [&](Level& value) noexcept {
        for (const InstancedStruct<>& element : value.Placements()) {
            const PrefabPlacement* placement = element.Get<PrefabPlacement>();
            if (placement == nullptr ||
                !out.TryPushBack(PlacementRow{placement->instanceGuid, placement->prefab.asset})) {
                return false;
            }
        }

        return true;
    });
    return read && read.Value();
}

// MissingPrefabId로 SubobjectActor 하나를 root로 한 prefab을 만든다.
bool AuthorLatePrefab(PlacementScene& scene) noexcept {
    auto level = scene.author->CreateLevel("Late");
    if (!level) {
        return false;
    }

    SpawnParams params;
    params.level = level.Value();
    auto actor = scene.author->SpawnActor<SubobjectActor>(params);
    auto logical = ParseLogicalPath(scene.env.allocator, LatePrefabPath);
    if (!actor || !logical ||
        !scene.set->Create(logical.Value(), GeneratedType<PrefabAsset>::Id(),
                           FixedId(MissingPrefabId))) {
        return false;
    }

    const ObjectHandle roots[] = {actor.Value()};
    return SavePrefab(scene.env.allocator, *scene.set, scene.lock, *scene.author,
                      MakePrefabBodySaveInput(roots), FixedId(MissingPrefabId))
        .IsOk();
}

// armed인 동안 모든 할당을 실패시키는 allocator다(보관 사본 할당 실패를 결정적으로 만든다).
class ArmedFailingAllocator final : public Allocator {
public:
    explicit ArmedFailingAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (armed) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    bool armed = false;

private:
    Allocator& inner_;
};

// 원형 공급이 불리면 allocator를 armed로 두고 NotFound를 돌려준다(spawn 실패 뒤 보관 사본 할당이
// 실패한다).
Result<PrefabPlacementSource> ArmAndMiss(AssetId, AssetDiagnostic*, void* user) noexcept {
    static_cast<ArmedFailingAllocator*>(user)->armed = true;
    return Result<PrefabPlacementSource>::Failure(ErrorCode::NotFound);
}

} // namespace

// 없는 prefab 배치 둘만 있는 레벨: 열면 실패 2·보관 2이고 읽기 전용이 아니다. 저장하면 sync가 보관
// 사본을 원래 byte 그대로 내므로 본문이 sync 없이 쓴 본문과 같고, 다시 열어 저장해도 같다.
TEST(PrefabPlacement_FailedSpawnKeptOnSave) {
    PlacementScene scene("prefab-placement-failed-kept");
    REQUIRE(scene.ready);
    const Guid instances[] = {SecondInstance, ThirdInstance};
    const uint64 assets[] = {MissingPrefabId, MissingPrefabId};
    const Transform at[] = {At(0.0, SecondY, 0.0), At(0.0, 0.0, ThirdZ)};
    REQUIRE(WritePlacements(scene, 41, instances, assets, at));
    Array<uint8> written(scene.env.allocator);
    REQUIRE(scene.Body(written));

    for (uint64 salt = 42; salt <= 43; ++salt) {
        EditorSide side(scene);
        REQUIRE(side.Start(salt));
        auto opened = side.Open();
        REQUIRE(opened);
        CHECK(opened.Value().failedPlacements == 2 && !opened.Value().readOnly);
        CHECK(side.placements->FailedCount(side.level) == 2);
        CHECK(side.placements->Stats().failed == 2);
        CHECK(side.prefabs->InstanceCount() == 0);
        const EditorPackageInfo* info = scene.set->Find(FixedId(LevelId));
        REQUIRE(info != nullptr);
        CHECK(!info->readOnly);

        REQUIRE(side.Save());
        Array<PlacementRow> rows(scene.env.allocator);
        REQUIRE(ReadRows(*side.world, side.level, rows));
        REQUIRE(rows.Size() == 2);
        CHECK(rows[0].instance == SecondInstance && rows[0].asset == FixedId(MissingPrefabId));
        CHECK(rows[1].instance == ThirdInstance && rows[1].asset == FixedId(MissingPrefabId));
        Array<uint8> saved(scene.env.allocator);
        REQUIRE(scene.Body(saved));
        CHECK(SameBytes(written, saved));
        // 저장해도 보관은 그대로다(다음 저장도 같은 원소를 낸다).
        CHECK(side.placements->FailedCount(side.level) == 2);
    }
}

// 없는 prefab 배치는 다시 시도해도 실패하면 보관에 남는다(Stats failed도 센다). prefab을 만든 뒤
// 다시 시도하면 추적 인스턴스가 되고 보관이 빈다 — 저장 원소는 추적 기록이다. 모르는 Level은
// StaleHandle이고, 파괴한 Level의 보관은 지운다(FailedCount 0).
TEST(PrefabPlacement_FailedSpawnRetried) {
    PlacementScene scene("prefab-placement-failed-retry");
    REQUIRE(scene.ready);
    const Guid instances[] = {FirstInstance, SecondInstance};
    const uint64 assets[] = {PrefabId, MissingPrefabId};
    const Transform at[] = {At(FirstX, 0.0, 0.0), At(0.0, SecondY, 0.0)};
    REQUIRE(WritePlacements(scene, 44, instances, assets, at));

    EditorSide side(scene);
    REQUIRE(side.Start(45));
    auto opened = side.Open();
    REQUIRE(opened);
    CHECK(opened.Value().failedPlacements == 1 && !opened.Value().readOnly);
    CHECK(side.placements->FailedCount(side.level) == 1);
    CHECK(side.prefabs->InstanceCount() == 1);

    auto still = RetryFailedPrefabPlacements(*side.placements, side.level);
    REQUIRE(still);
    CHECK(still.Value() == 1);
    CHECK(side.placements->FailedCount(side.level) == 1);
    CHECK(side.placements->Stats().failed == 2);

    REQUIRE(AuthorLatePrefab(scene));
    auto retried = RetryFailedPrefabPlacements(*side.placements, side.level);
    REQUIRE(retried);
    CHECK(retried.Value() == 0);
    CHECK(side.placements->FailedCount(side.level) == 0);
    CHECK(side.prefabs->InstanceCount() == 2);
    const PrefabInstanceId late = side.prefabs->FindInstanceByGuid(SecondInstance);
    REQUIRE(late.IsValid());
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(late);
    REQUIRE(record != nullptr);
    CHECK(record->transform.translation == Vec3d(0.0, SecondY, 0.0));
    // 보관이 비면 다시 시도는 할 일이 없다.
    auto again = RetryFailedPrefabPlacements(*side.placements, side.level);
    REQUIRE(again);
    CHECK(again.Value() == 0);
    CHECK(side.prefabs->InstanceCount() == 2);

    REQUIRE(side.Save());
    Array<PlacementRow> rows(scene.env.allocator);
    REQUIRE(ReadRows(*side.world, side.level, rows));
    REQUIRE(rows.Size() == 2);
    CHECK(rows[0].instance == FirstInstance && rows[0].asset == FixedId(PrefabId));
    CHECK(rows[1].instance == SecondInstance && rows[1].asset == FixedId(MissingPrefabId));

    // 모르는 Level은 StaleHandle이다.
    CHECK(RetryFailedPrefabPlacements(*side.placements, ObjectHandle{}).Error() ==
          ErrorCode::StaleHandle);
    CHECK(side.placements->FailedCount(ObjectHandle{}) == 0);

    // 파괴한 Level의 보관은 지운다: 실패 배치만 둔 서브 Level을 펼친 뒤 파괴한다.
    auto sub = side.world->CreateLevel("Lost");
    REQUIRE(sub);
    const ObjectHandle destroyed = sub.Value();
    Array<InstancedStruct<>> placements(scene.env.allocator);
    InstancedStruct<> element;
    REQUIRE(element.Emplace<PrefabPlacement>(scene.env.types, scene.env.allocator));
    REQUIRE(side.Placement(ThirdInstance, NeverPrefabId, At(0.0, 0.0, ThirdZ),
                           *element.Get<PrefabPlacement>()));
    REQUIRE(placements.TryPushBack(Move(element)));
    REQUIRE(side.world->SetLevelPlacements(destroyed, Move(placements)));
    auto spawned = side.world->SpawnLevelPlacements(destroyed);
    REQUIRE(spawned);
    CHECK(spawned.Value() == 1);
    CHECK(side.placements->FailedCount(destroyed) == 1);
    CHECK(side.placements->FailedCount(side.level) == 0);
    // Actor가 남은 Level은 파괴를 요청해도 Settle까지 파괴 대기다(빈 Level은 바로 회수된다).
    SpawnParams resident;
    resident.level = destroyed;
    REQUIRE(side.world->SpawnActor<SubobjectActor>(resident));
    REQUIRE(side.world->DestroyLevel(destroyed));
    // 파괴 대기 Level에는 다시 펼치지 않는다(보관은 Settle 전까지 남는다).
    CHECK(RetryFailedPrefabPlacements(*side.placements, destroyed).Error() == ErrorCode::Destroyed);
    CHECK(side.placements->FailedCount(destroyed) == 1);
    REQUIRE(side.world->Settle());
    CHECK(side.placements->FailedCount(destroyed) == 0);
    CHECK(RetryFailedPrefabPlacements(*side.placements, destroyed).Error() ==
          ErrorCode::StaleHandle);
    // 다른 Level의 다시 시도는 그대로 된다(지운 항목이 섞이지 않는다).
    auto rest = RetryFailedPrefabPlacements(*side.placements, side.level);
    REQUIRE(rest);
    CHECK(rest.Value() == 0);
}

// 추적·보관이 섞인 저장 순서는 instanceGuid 순이다(sync 없이 거꾸로 쓴 기록이라도): First·Third는
// 펼치고 Second는 보관 — 저장 원소는 First·Second·Third이고 두 번 저장한 본문이 같다. Tryout 목적
// sync도 보관 원소를 같은 순서로 낸다.
TEST(PrefabPlacement_FailedSpawnOrderDeterministic) {
    PlacementScene scene("prefab-placement-failed-order");
    REQUIRE(scene.ready);
    const Guid instances[] = {ThirdInstance, SecondInstance, FirstInstance};
    const uint64 assets[] = {PrefabId, MissingPrefabId, PrefabId};
    const Transform at[] = {At(0.0, 0.0, ThirdZ), At(0.0, SecondY, 0.0), At(FirstX, 0.0, 0.0)};
    REQUIRE(WritePlacements(scene, 47, instances, assets, at));

    EditorSide side(scene);
    REQUIRE(side.Start(48));
    auto opened = side.Open();
    REQUIRE(opened);
    CHECK(opened.Value().failedPlacements == 1 && !opened.Value().readOnly);
    CHECK(side.prefabs->InstanceCount() == 2);

    Array<InstancedStruct<>> preview(scene.env.allocator);
    REQUIRE(side.sync->Collect(side.level, LevelPlacementSyncPurpose::Tryout, preview));
    REQUIRE(preview.Size() == 3);
    const Guid expected[] = {FirstInstance, SecondInstance, ThirdInstance};
    for (usize index = 0; index < preview.Size(); ++index) {
        const PrefabPlacement* placement = preview[index].Get<PrefabPlacement>();
        REQUIRE(placement != nullptr);
        CHECK(placement->instanceGuid == expected[index]);
    }

    REQUIRE(side.Save());
    Array<PlacementRow> rows(scene.env.allocator);
    REQUIRE(ReadRows(*side.world, side.level, rows));
    REQUIRE(rows.Size() == 3);
    for (usize index = 0; index < rows.Size(); ++index) {
        CHECK(rows[index].instance == expected[index]);
    }

    CHECK(rows[1].asset == FixedId(MissingPrefabId));
    Array<uint8> once(scene.env.allocator);
    REQUIRE(scene.Body(once));
    REQUIRE(side.Save());
    Array<uint8> twice(scene.env.allocator);
    REQUIRE(scene.Body(twice));
    CHECK(SameBytes(once, twice));
    CHECK(side.placements->FailedCount(side.level) == 1);
}

// 펼치지 못한 배치의 보관 사본을 만들지 못하면 spawn hook이 오류를 돌려준다: World가 그 Level에
// 보관 못 한 표지를 두어 열기가 읽기 전용이고 Save sync는 DependencyFailed다(저장이 그 배치를
// 조용히 지우지 않는다). 보관 수는 0이다.
TEST(PrefabPlacement_FailedSpawnUnkeptRefusesSave) {
    PlacementScene scene("prefab-placement-failed-unkept");
    REQUIRE(scene.ready);
    const Guid instances[] = {SecondInstance};
    const uint64 assets[] = {MissingPrefabId};
    const Transform at[] = {At(0.0, SecondY, 0.0)};
    REQUIRE(WritePlacements(scene, 52, instances, assets, at));

    ArmedFailingAllocator failing(scene.env.allocator);
    EditorSide side(scene);
    REQUIRE(side.Start(53));
    // 서비스를 armed 공급·실패 allocator로 다시 만든다(sync 몫이 먼저 풀린다).
    side.sync.Reset();
    side.placements.Reset();
    PrefabPlacementArchetypes archetypes;
    archetypes.resolve = &ArmAndMiss;
    archetypes.user = &failing;
    auto bound = PrefabLevelPlacements::Create(failing, *side.prefabs, archetypes);
    REQUIRE(bound);
    side.placements = Move(bound.Value());
    auto synced = PrefabPlacementSync::Create(scene.env.allocator, *side.placements);
    REQUIRE(synced);
    side.sync = Move(synced.Value());

    auto opened = side.Open();
    failing.armed = false;
    REQUIRE(opened);
    CHECK(opened.Value().failedPlacements == 1 && opened.Value().unkeptPlacements == 1);
    CHECK(opened.Value().readOnly);
    CHECK(side.placements->FailedCount(side.level) == 0);
    CHECK(side.world->SyncLevelPlacements(side.level, LevelPlacementSyncPurpose::Save).Error() ==
          ErrorCode::DependencyFailed);
    Array<PlacementRow> rows(scene.env.allocator);
    REQUIRE(ReadRows(*side.world, side.level, rows));
    REQUIRE(rows.Size() == 1);
    CHECK(rows[0].instance == SecondInstance);
}

// 빈 instanceGuid 둘과 같은 instanceGuid 둘(서로 다른 없는 prefab)은 모두 따로 보관된다 — 같은
// Guid끼리는 원래 원소 순서이고 빈 Guid가 앞이다. 저장 원소는 넷이며 다시 열어 저장해도 본문이
// 같다.
TEST(PrefabPlacement_FailedSpawnDuplicateGuidsKept) {
    PlacementScene scene("prefab-placement-failed-duplicate");
    REQUIRE(scene.ready);
    const Guid instances[] = {SecondInstance, Guid{}, SecondInstance, Guid{}};
    const uint64 assets[] = {NeverPrefabId, MissingPrefabId, MissingPrefabId, NeverPrefabId};
    const Transform at[] = {At(FirstX, 0.0, 0.0), At(0.0, SecondY, 0.0), At(0.0, 0.0, ThirdZ),
                            At(FirstX, SecondY, 0.0)};
    REQUIRE(WritePlacements(scene, 49, instances, assets, at));

    const Guid expectedInstances[] = {Guid{}, Guid{}, SecondInstance, SecondInstance};
    const uint64 expectedAssets[] = {MissingPrefabId, NeverPrefabId, NeverPrefabId,
                                     MissingPrefabId};
    Array<uint8> first(scene.env.allocator);
    for (uint64 salt = 50; salt <= 51; ++salt) {
        EditorSide side(scene);
        REQUIRE(side.Start(salt));
        auto opened = side.Open();
        REQUIRE(opened);
        CHECK(opened.Value().failedPlacements == 4 && !opened.Value().readOnly);
        CHECK(side.placements->FailedCount(side.level) == 4);

        REQUIRE(side.Save());
        Array<PlacementRow> rows(scene.env.allocator);
        REQUIRE(ReadRows(*side.world, side.level, rows));
        REQUIRE(rows.Size() == 4);
        for (usize index = 0; index < rows.Size(); ++index) {
            CHECK(rows[index].instance == expectedInstances[index]);
            CHECK(rows[index].asset == FixedId(expectedAssets[index]));
        }

        Array<uint8> saved(scene.env.allocator);
        REQUIRE(scene.Body(saved));
        if (salt == 50) {
            first = Move(saved);
        } else {
            CHECK(SameBytes(first, saved));
        }

        CHECK(side.placements->FailedCount(side.level) == 4);
    }
}

// 보관한 배치를 꺼내면 저장에서 빠지고, 꺼낸 순서의 거꾸로 돌려주면 원소 순서와 본문 byte가 꺼내기
// 전과 같다(같은 instanceGuid의 원소 둘 포함). 거부하면 보관도 넘긴 원소도 그대로다.
TEST(PrefabPlacement_TakeAndReturnKept) {
    PlacementScene scene("prefab-placement-take-kept");
    REQUIRE(scene.ready);
    const Guid instances[] = {SecondInstance, Guid{}, SecondInstance};
    const uint64 assets[] = {NeverPrefabId, MissingPrefabId, MissingPrefabId};
    const Transform at[] = {At(FirstX, 0.0, 0.0), At(0.0, SecondY, 0.0), At(0.0, 0.0, ThirdZ)};
    REQUIRE(WritePlacements(scene, 54, instances, assets, at));
    EditorSide side(scene);
    REQUIRE(side.Start(55));
    REQUIRE(side.Open());
    REQUIRE(side.Save());
    Array<uint8> before(scene.env.allocator);
    REQUIRE(scene.Body(before));
    PrefabLevelPlacements& kept = *side.placements;
    REQUIRE(kept.FailedCount(side.level) == 3);

    InstancedStruct<> first;
    InstancedStruct<> second;
    REQUIRE(kept.TakeKept(side.level, SecondInstance, first));
    REQUIRE(kept.TakeKept(side.level, SecondInstance, second));
    CHECK(first.Get<PrefabPlacement>()->prefab.asset == FixedId(NeverPrefabId));
    CHECK(second.Get<PrefabPlacement>()->prefab.asset == FixedId(MissingPrefabId));
    CHECK(kept.FailedCount(side.level) == 1);
    CHECK(kept.TakeKept(side.level, SecondInstance, first).Error() == ErrorCode::NotFound);
    CHECK(kept.TakeKept(ObjectHandle{}, Guid{}, first).Error() == ErrorCode::StaleHandle);
    CHECK(first.Get<PrefabPlacement>()->prefab.asset == FixedId(NeverPrefabId));

    REQUIRE(side.Save());
    Array<PlacementRow> rows(scene.env.allocator);
    REQUIRE(ReadRows(*side.world, side.level, rows));
    REQUIRE(rows.Size() == 1);
    CHECK(rows[0].instance == Guid{});

    InstancedStruct<> empty;
    CHECK(kept.ReturnKept(side.level, empty).Error() == ErrorCode::TypeMismatch);
    CHECK(kept.ReturnKept(ObjectHandle{}, second).Error() == ErrorCode::StaleHandle);
    CHECK(!second.IsEmpty() && kept.FailedCount(side.level) == 1);
    REQUIRE(kept.ReturnKept(side.level, second));
    REQUIRE(kept.ReturnKept(side.level, first));
    CHECK(first.IsEmpty() && second.IsEmpty());
    CHECK(kept.FailedCount(side.level) == 3);
    REQUIRE(side.Save());
    Array<uint8> after(scene.env.allocator);
    REQUIRE(scene.Body(after));
    CHECK(SameBytes(before, after));
}

} // namespace rocks::prefab_placement_failed_tests_file
