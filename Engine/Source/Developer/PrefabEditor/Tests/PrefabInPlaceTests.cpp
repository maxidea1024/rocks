#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <TestSupport/Test.h>
#include "PrefabInPlaceTestScene.h"

// 제자리 갱신의 기본·값 종류·건너뛰기 시험이다(Docs/Design/Prefab/16-Pf7bInPlace.ko.md 16.24.8절
// PF7b): 원형 값만 바뀐 전파는 id·handle을 지키고 (옛·새 원형 차이 − 지금 기록) 단위만 쓴다.
namespace rocks::prefab_placement_test::in_place_file {

using namespace in_place_test;
using reflection_text::AssignmentKind;
using reflection_text::TextAssignment;

namespace {

// 바깥 Actor가 Transient·복제 제외 필드에 둔 값이다.
constexpr int32 CachedValue = 3;
constexpr uint32 TransientMarker = 7;
// Name key 시험의 인스턴스 값이다(텍스트 대입 "7"과 같다).
constexpr int32 NameKeyInstanceValue = 7;

// 레벨 인스턴스 하나에 명시 override를 주는 sync fill이다.
struct ExplicitFill {
    static Result<void> Fill(PrefabInstanceId, const PrefabInstanceRecord&,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        input.explicitOverrides = &static_cast<ExplicitFill*>(user)->overrides;
        return Result<void>::Success();
    }

    explicit ExplicitFill(Allocator& allocator) noexcept : overrides(allocator) {
    }

    PrefabExplicitOverrides overrides;
};

// scene의 sync를 inputs로 다시 만든다.
bool ResetSync(InPlaceScene& scene, const PrefabPlacementInputs& inputs) noexcept {
    scene.save.side.sync.Reset();
    auto synced = PrefabPlacementSync::Create(scene.Alloc(), *scene.save.side.placements, inputs);
    if (!synced) {
        return false;
    }

    scene.save.side.sync = Move(synced.Value());
    return true;
}

PrefabRebaseOptions WithStats(PrefabRebaseStats& stats) noexcept {
    PrefabRebaseOptions options;
    options.stats = &stats;
    return options;
}

// 제자리 갱신을 단언한다(결과·계수).
void CheckInPlace(const PrefabRebaseResult& result, PrefabInstanceId id) noexcept {
    CHECK(result.error == ErrorCode::None);
    CHECK(result.rebased);
    CHECK(result.inPlace);
    CHECK(result.current == id);
}

} // namespace

// 원형 값 하나를 바꿔 전파하면 id·노드 handle이 그대로이고 값이 새 값이다. 계수는 제자리 1·훑기
// 0이고 추적 항목 키는 새 원형 키다. 다시 부르면 키가 같아 아무것도 하지 않는다.
TEST(PrefabInPlace_ValueChangeKeepsHandles) {
    InPlaceScene scene("prefab-in-place-value");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle main = scene.Node(placed.Value(), scene.mainNode);
    const ObjectHandle side = scene.Node(placed.Value(), scene.sideNode);
    REQUIRE(!main.IsNull() && !side.IsNull());
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    PrefabRebaseStats stats;
    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result, WithStats(stats)));
    CheckInPlace(result, placed.Value());
    CHECK(scene.Node(placed.Value(), scene.mainNode) == main);
    CHECK(scene.Node(placed.Value(), scene.sideNode) == side);
    CHECK(ValueOf(scene.Edit(), main) == RevisedValue);
    CHECK(stats.inPlace == 1);
    CHECK(stats.rebased == 1);
    CHECK(stats.bodyWalks == 0);
    CHECK(stats.failed == 0);
    const PrefabInstanceRecord* record = scene.Prefabs().FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    auto archetype = scene.CurrentArchetype();
    REQUIRE(archetype.Get() != nullptr);
    CHECK(record->resolvedRevision == archetype->ResolvedRevision());

    PrefabRebaseResult again(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), again));
    CHECK(!again.rebased);
    CHECK(!again.inPlace);
}

// 인스턴스가 override한 단위는 원형이 바뀌어도 지금 값이고, 다른 Actor의 바뀐 값은 새 값이다.
TEST(PrefabInPlace_OverriddenUnitKept) {
    InPlaceScene scene("prefab-in-place-overridden");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle main = scene.Node(placed.Value(), scene.mainNode);
    const ObjectHandle side = scene.Node(placed.Value(), scene.sideNode);
    REQUIRE(SetValue(scene.Edit(), main, InstanceValue));
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(SetScore(scene.Edit(), scene.side, RevisedScore));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(ValueOf(scene.Edit(), main) == InstanceValue);
    CHECK(ScoreOf(scene.Edit(), side) == RevisedScore);
}

// 묶어 저장하는 배열(Packed)도 값 하나처럼 전파된다: 고치지 않은 인스턴스는 새 원형 값을 받고,
// 고친 인스턴스는 제 값을 지킨다(원형 본문은 묶음, 인스턴스 기록은 태그형 — Docs/Design/
// PackedStructArray.ko.md 6.2절).
TEST(PrefabInPlace_PackedArray) {
    InPlaceScene scene("prefab-in-place-packed");
    REQUIRE(scene.ready);
    REQUIRE(SetPoints(scene.Edit(), scene.main, BaseValue));
    REQUIRE(scene.Resave());
    auto plain = scene.Place(FirstInstance);
    auto edited = scene.Place(SecondInstance);
    REQUIRE((plain && edited));
    const ObjectHandle plainMain = scene.Node(plain.Value(), scene.mainNode);
    const ObjectHandle editedMain = scene.Node(edited.Value(), scene.mainNode);
    REQUIRE((!plainMain.IsNull() && !editedMain.IsNull()));
    REQUIRE(PointsAre(scene.Edit(), plainMain, BaseValue));
    REQUIRE(SetPoints(scene.Edit(), editedMain, InstanceValue));
    REQUIRE(SetPoints(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    PrefabRebaseResult plainResult(scene.Alloc());
    REQUIRE(scene.Rebase(plain.Value(), plainResult));
    CheckInPlace(plainResult, plain.Value());
    CHECK(PointsAre(scene.Edit(), plainMain, RevisedValue));
    PrefabRebaseResult editedResult(scene.Alloc());
    REQUIRE(scene.Rebase(edited.Value(), editedResult));
    CheckInPlace(editedResult, edited.Value());
    CHECK(PointsAre(scene.Edit(), editedMain, InstanceValue));
}

// 원형과 같은 값의 명시 override 단위는 원형이 바뀌어도 새 원형 값으로 바뀌지 않는다(지금 기록이
// 그 단위를 담는다).
TEST(PrefabInPlace_ExplicitSameValueKept) {
    InPlaceScene scene("prefab-in-place-explicit");
    REQUIRE(scene.ready);
    ExplicitFill fill(scene.Alloc());
    auto lease = scene.save.scene.env.types.Acquire(GeneratedType<PrefabOverrideActor>::Id());
    REQUIRE(lease);
    const PathStep valueSteps[] = {{FieldOf<PrefabOverrideActor>("value")}};
    REQUIRE(fill.overrides.Add(PrefabNodeRef(scene.mainNode), lease.Value(), valueSteps));
    REQUIRE(ResetSync(scene, PrefabPlacementInputs{&ExplicitFill::Fill, &fill}));
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle main = scene.Node(placed.Value(), scene.mainNode);
    REQUIRE(ValueOf(scene.Edit(), main) == BaseValue);
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(ValueOf(scene.Edit(), main) == BaseValue);
}

// 원형에서 바뀌지 않은 단위는 쓰지 않아 통지가 없다(main 값만 바꾸면 owner part Component는 통지를
// 받지 않는다).
TEST(PrefabInPlace_UnchangedUnitNotWritten) {
    InPlaceScene scene("prefab-in-place-unchanged");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle owner = scene.Node(placed.Value(), scene.ownerNode);
    const ObjectHandle part = PartOf(scene.Edit(), owner);
    const ObjectHandle root = RootOf(scene.Edit(), owner);
    REQUIRE(!part.IsNull() && !root.IsNull());
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    NotifyCount partNotices(scene.Edit(), part);
    NotifyCount rootNotices(scene.Edit(), root);
    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(partNotices.count == 0);
    CHECK(rootNotices.count == 0);
}

// Transient·복제 제외 필드의 지금 값과 바깥에서 잡은 handle은 남는다(제자리는 상태를 지킨다 —
// 다시 spawn은 생성자 값으로 되돌린다).
TEST(PrefabInPlace_TransientStateKept) {
    InPlaceScene scene("prefab-in-place-transient");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle main = scene.Node(placed.Value(), scene.mainNode);
    REQUIRE(ReadOverride<bool>(scene.Edit(), main, false, [](PrefabOverrideActor& actor) noexcept {
        actor.cached = CachedValue;
        return actor.transientMarkers.Add(TransientMarker).IsOk();
    }));
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(scene.Edit().HasActor(main));
    CHECK(ReadOverride<int32>(scene.Edit(), main, -1, [](PrefabOverrideActor& actor) noexcept {
              return actor.cached;
          }) == CachedValue);
    CHECK(ReadOverride<bool>(scene.Edit(), main, false, [](PrefabOverrideActor& actor) noexcept {
        return actor.transientMarkers.Contains(TransientMarker);
    }));
    CHECK(ValueOf(scene.Edit(), main) == RevisedValue);
}

// 원형 참조가 다른 노드로 바뀌면 그 노드의 지금 인스턴스 handle을 가리킨다.
TEST(PrefabInPlace_ReferenceUnit) {
    InPlaceScene scene("prefab-in-place-reference");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle main = scene.Node(placed.Value(), scene.mainNode);
    const ObjectHandle side = scene.Node(placed.Value(), scene.sideNode);
    const ObjectHandle owner = scene.Node(placed.Value(), scene.ownerNode);
    REQUIRE(PartnerOf(scene.Edit(), main) == side);
    REQUIRE(SetPartner(scene.Edit(), scene.main, scene.owner));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(PartnerOf(scene.Edit(), main) == owner);
}

// 인스턴스가 지운 노드를 원형 참조가 가리키게 바뀌면 null이다(spawn이 지운 노드 참조를 null로 두는
// 것과 같다).
TEST(PrefabInPlace_ReferenceToRemovedNode) {
    InPlaceScene scene("prefab-in-place-reference-removed");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle main = scene.Node(placed.Value(), scene.mainNode);
    const ObjectHandle owner = scene.Node(placed.Value(), scene.ownerNode);
    REQUIRE(scene.Edit().DestroyActor(owner));
    REQUIRE(scene.Edit().Settle());
    REQUIRE(SetPartner(scene.Edit(), scene.main, scene.owner));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(PartnerOf(scene.Edit(), main).IsNull());
}

// 원형 SoftEntityId가 바뀌면 이 인스턴스의 파생 ID다(그 노드 Actor의 지금 Entity).
TEST(PrefabInPlace_SoftEntityId) {
    InPlaceScene scene("prefab-in-place-soft-entity");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle side = scene.Node(placed.Value(), scene.sideNode);
    const ObjectHandle main = scene.Node(placed.Value(), scene.mainNode);
    REQUIRE(SoftEntityOf(scene.Edit(), side) == Guid{});
    REQUIRE(SetSoftEntity(scene.Edit(), scene.side, scene.mainNode));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    const Guid expected = EntityOf(scene.Edit(), main);
    CHECK(expected == DerivePrefabEntityId(FirstInstance, scene.mainNode));
    CHECK(SoftEntityOf(scene.Edit(), side) == expected);
}

// 원형 Map의 key 더하기·지우기·값 바꾸기가 들어가고 인스턴스 key override는 남는다.
TEST(PrefabInPlace_KeyedContainer) {
    InPlaceScene scene("prefab-in-place-keyed");
    REQUIRE(scene.ready);
    const TextAssignment authored[] = {{AssignmentKind::Set, "scores[1]", "10", 0},
                                       {AssignmentKind::Set, "scores[2]", "20", 1},
                                       {AssignmentKind::Set, "scores[4]", "40", 2}};
    REQUIRE(AssignText(scene.Edit(), scene.main, authored, scene.Alloc()));
    REQUIRE(scene.Resave());
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle main = scene.Node(placed.Value(), scene.mainNode);
    const TextAssignment instance[] = {{AssignmentKind::Set, "scores[2]", "99", 0}};
    REQUIRE(AssignText(scene.Edit(), main, instance, scene.Alloc()));
    const TextAssignment revised[] = {{AssignmentKind::Set, "scores[1]", "11", 0},
                                      {AssignmentKind::Erase, "scores[2]", "", 1},
                                      {AssignmentKind::Erase, "scores[4]", "", 2},
                                      {AssignmentKind::Set, "scores[3]", "30", 3}};
    REQUIRE(AssignText(scene.Edit(), scene.main, revised, scene.Alloc()));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(ScoreAt(scene.Edit(), main, 1) == 11);
    CHECK(ScoreAt(scene.Edit(), main, 2) == 99);
    CHECK(ScoreAt(scene.Edit(), main, 3) == 30);
    CHECK(ScoreAt(scene.Edit(), main, 4) == -1);
}

// setter 필드(SceneComponent relativeTransform)는 setter로 한 번 쓴다(멤버 단위가 여럿이어도 통지
// 한 번).
TEST(PrefabInPlace_SetterField) {
    InPlaceScene scene("prefab-in-place-setter");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle part = PartOf(scene.Edit(), scene.Node(placed.Value(), scene.ownerNode));
    REQUIRE(!part.IsNull());
    REQUIRE(SetRelativeLocation(scene.Edit(), PartOf(scene.Edit(), scene.owner),
                                Vec3d(PartX, PartX, PartX)));
    REQUIRE(scene.Resave());

    uint32 notices = 0;
    auto counted = scene.Edit().Objects().TrySubscribe(
        scene.Edit().Access(), part, NotifyTarget{FieldOf<SceneComponent>("relativeTransform")},
        FieldChangeDelegate::CreateLambda([&notices](ObjectHandle, Guid) noexcept { ++notices; }));
    REQUIRE(counted);
    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    (void)scene.Edit().Objects().Unsubscribe(scene.Edit().Access(), counted.Value());
    CheckInPlace(result, placed.Value());
    CHECK(RelativeOf(scene.Edit(), part).translation == Vec3d(PartX, PartX, PartX));
    CHECK(notices == 1);
}

// B가 Name key "Foo"를 더하고 인스턴스가 "foo"를 기록했으면 인스턴스 값이 남고 "Foo"는 들어오지
// 않는다(컨테이너 동등 규칙 — Name은 대소문자 무시).
TEST(PrefabInPlace_NameKeyCase) {
    InPlaceScene scene("prefab-in-place-name-key");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle main = scene.Node(placed.Value(), scene.mainNode);
    const TextAssignment instance[] = {{AssignmentKind::Set, "nameScores[foo]", "7", 0}};
    REQUIRE(AssignText(scene.Edit(), main, instance, scene.Alloc()));
    const TextAssignment revised[] = {{AssignmentKind::Set, "nameScores[Foo]", "1", 0}};
    REQUIRE(AssignText(scene.Edit(), scene.main, revised, scene.Alloc()));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(ReadOverride<bool>(scene.Edit(), main, false, [](PrefabOverrideActor& actor) noexcept {
        if (actor.nameScores.Count() != 1) {
            return false;
        }

        // 항목 하나가 인스턴스 값이다("Foo"를 넣었으면 값이 원형 값이거나 항목이 둘이다).
        for (const auto& entry : actor.nameScores) {
            return entry.value == NameKeyInstanceValue;
        }

        return false;
    }));
}

// 인스턴스가 지운 key를 B가 바꿔도 지운 채로 남는다.
TEST(PrefabInPlace_InstanceRemovedKeyKept) {
    InPlaceScene scene("prefab-in-place-removed-key");
    REQUIRE(scene.ready);
    const TextAssignment authored[] = {{AssignmentKind::Set, "scores[1]", "10", 0},
                                       {AssignmentKind::Set, "scores[2]", "20", 1}};
    REQUIRE(AssignText(scene.Edit(), scene.main, authored, scene.Alloc()));
    REQUIRE(scene.Resave());
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle main = scene.Node(placed.Value(), scene.mainNode);
    const TextAssignment erase[] = {{AssignmentKind::Erase, "scores[2]", "", 0}};
    REQUIRE(AssignText(scene.Edit(), main, erase, scene.Alloc()));
    const TextAssignment revised[] = {{AssignmentKind::Set, "scores[2]", "25", 0}};
    REQUIRE(AssignText(scene.Edit(), scene.main, revised, scene.Alloc()));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(ScoreAt(scene.Edit(), main, 2) == -1);
    CHECK(ScoreAt(scene.Edit(), main, 1) == 10);
}

// B가 key 순서만 바꾸면 쓰기가 없다(인스턴스 Set 순서가 그대로).
TEST(PrefabInPlace_KeyOrderOnly) {
    InPlaceScene scene("prefab-in-place-key-order");
    REQUIRE(scene.ready);
    const TextAssignment authored[] = {{AssignmentKind::Set, "markers[1]", "", 0},
                                       {AssignmentKind::Set, "markers[2]", "", 1}};
    REQUIRE(AssignText(scene.Edit(), scene.main, authored, scene.Alloc()));
    REQUIRE(scene.Resave());
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle main = scene.Node(placed.Value(), scene.mainNode);
    // 원형을 2, 1 순서로 다시 쓴다(같은 key의 지우기와 넣기는 한 묶음에 못 둔다).
    const TextAssignment erased[] = {{AssignmentKind::Erase, "markers[1]", "", 0}};
    REQUIRE(AssignText(scene.Edit(), scene.main, erased, scene.Alloc()));
    const TextAssignment readded[] = {{AssignmentKind::Set, "markers[1]", "", 0}};
    REQUIRE(AssignText(scene.Edit(), scene.main, readded, scene.Alloc()));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(ReadOverride<bool>(scene.Edit(), main, false, [](PrefabOverrideActor& actor) noexcept {
        uint32 order[2] = {};
        usize count = 0;
        for (const uint32 marker : actor.markers) {
            if (count < 2) {
                order[count] = marker;
            }

            ++count;
        }

        return count == 2 && order[0] == 1 && order[1] == 2;
    }));
}

// 앵커 있는 최상위 root의 원형 relativeTransform이 바뀌면 prefab 공간 값이 들어가고 앵커는 그대로라
// 월드 자리가 다시 spawn과 같다.
TEST(PrefabInPlace_AnchoredRootTransform) {
    InPlaceScene scene("prefab-in-place-anchored-root");
    REQUIRE(scene.ready);
    const Transform at = At(FirstX, SecondY, 0.0);
    auto placed = scene.Place(FirstInstance, at);
    REQUIRE(placed);
    const ObjectHandle root = RootOf(scene.Edit(), scene.Node(placed.Value(), scene.ownerNode));
    REQUIRE(scene.Edit().GetComponentAnchor(root));
    REQUIRE(SetRelativeLocation(scene.Edit(), RootOf(scene.Edit(), scene.owner),
                                Vec3d(PartX, 0.0, RootHeight)));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(RelativeOf(scene.Edit(), root).translation == Vec3d(PartX, 0.0, RootHeight));
    auto anchor = scene.Edit().GetComponentAnchor(root);
    REQUIRE(anchor);
    CHECK(anchor.Value().translation == at.translation);

    // 같은 자리에 새 원형으로 spawn한 인스턴스와 relative·world 위치가 같다.
    auto other = scene.Place(SecondInstance, at);
    REQUIRE(other);
    const ObjectHandle otherRoot = RootOf(scene.Edit(), scene.Node(other.Value(), scene.ownerNode));
    CHECK(RelativeOf(scene.Edit(), otherRoot).translation == Vec3d(PartX, 0.0, RootHeight));
    auto worldOf = [&](ObjectHandle handle) noexcept {
        return scene.Edit().With<SceneComponent>(
            handle, [](SceneComponent& value) noexcept { return value.WorldLocation(); });
    };
    auto inPlaceWorld = worldOf(root);
    auto spawnedWorld = worldOf(otherRoot);
    REQUIRE(inPlaceWorld && spawnedWorld);
    CHECK(inPlaceWorld.Value() == spawnedWorld.Value());
    CHECK(inPlaceWorld.Value() == at.translation + Vec3d(PartX, 0.0, RootHeight));
}

// 인스턴스가 지운 노드의 원형 값이 바뀌어도 오류 없이 건너뛴다.
TEST(PrefabInPlace_RemovedNodeSkipped) {
    InPlaceScene scene("prefab-in-place-removed-node");
    REQUIRE(scene.ready);
    auto placed = scene.Place();
    REQUIRE(placed);
    const ObjectHandle side = scene.Node(placed.Value(), scene.sideNode);
    const ObjectHandle main = scene.Node(placed.Value(), scene.mainNode);
    // 지운 노드를 가리키는 참조가 남지 않게 partner를 먼저 비운다.
    REQUIRE(SetPartner(scene.Edit(), main, ObjectHandle{}));
    REQUIRE(scene.Edit().DestroyActor(side));
    REQUIRE(scene.Edit().Settle());
    CHECK(scene.Node(placed.Value(), scene.sideNode).IsNull());
    REQUIRE(SetScore(scene.Edit(), scene.side, RevisedScore));
    REQUIRE(SetValue(scene.Edit(), scene.main, RevisedValue));
    REQUIRE(scene.Resave());

    PrefabRebaseResult result(scene.Alloc());
    REQUIRE(scene.Rebase(placed.Value(), result));
    CheckInPlace(result, placed.Value());
    CHECK(scene.Node(placed.Value(), scene.sideNode).IsNull());
    CHECK(ValueOf(scene.Edit(), main) == RevisedValue);
    CHECK(PartnerOf(scene.Edit(), main).IsNull());
}

// 4096을 넘는 배치(본문 1100 + 3000 노드 BigInner 중첩 둘 — 부분 그래프 셋, Docs/Design/Prefab/
// 30-Pf8cPartialGraphs.ko.md 16.38.3절 PF8c2)도 원형 값만 바뀐 전파는 제자리 갱신이다: 그래프
// 구간이 같아 같은 모양이고, 뒤 그래프 노드 handle이 그대로이며 값이 새 값이다. BigInner 첫 노드는
// 같은 prefab Actor를 강한 참조하는 link이고 다시 저장할 때 대상을 바꾼다: 갱신 뒤 뒤 그래프 link가
// 같은 중첩의 새 대상을 가리킨다(원형 record 참조를 원형 번호로 읽는다 — 16.38.1절 E8).
TEST(PrefabInPlace_MultiGraphFollowsArchetype) {
    constexpr uint64 BigInnerId = 5791;
    constexpr const char* BigInnerPath = "/Game/Prefabs/BigInner";
    constexpr uint32 InnerCount = 3000;
    constexpr uint32 BodyCount = 1100;
    constexpr usize Graphs = 3;
    constexpr Guid BigFirst{0x42494731ull, 1};
    constexpr Guid BigSecond{0x42494732ull, 2};
    SaveScene save("prefab-in-place-multigraph");
    REQUIRE(save.ready);
    Allocator& allocator = save.scene.env.allocator;
    World& world = *save.side.world;
    REQUIRE(save.NewPrefab(BigInnerId, BigInnerPath));
    Array<ObjectHandle> innerRoots(allocator);
    REQUIRE(innerRoots.TryPushBack(save.Spawn<world_fixture::PrefabLinkActor>()));
    while (innerRoots.Size() < InnerCount) {
        REQUIRE(innerRoots.TryPushBack(save.Spawn<SaveActor>()));
    }

    const ObjectHandle link = innerRoots[0];
    const ObjectHandle linked = innerRoots[1];
    const ObjectHandle relinked = innerRoots[2];
    auto point = [&](ObjectHandle target) noexcept {
        auto pointed = world.With<world_fixture::PrefabLinkActor>(
            link, [&](world_fixture::PrefabLinkActor& value) noexcept {
                return world.Objects().SetReference(world.Access(), link, value.strong, target);
            });
        REQUIRE(pointed);
    };
    point(linked);
    REQUIRE(save.Save(MakePrefabBodySaveInput(innerRoots.View()), BigInnerId));
    auto first = save.Place(BigFirst, BigInnerId, Transform{});
    auto second = save.Place(BigSecond, BigInnerId, Transform{});
    REQUIRE(first && second);
    Array<ObjectHandle> bodyRoots(allocator);
    for (uint32 index = 0; index < BodyCount; ++index) {
        REQUIRE(bodyRoots.TryPushBack(save.Spawn<SaveActor>()));
    }

    const PrefabInstanceId nestedIds[] = {first.Value(), second.Value()};
    REQUIRE(save.Save(save.Input(nestedIds, bodyRoots.View()), OuterId));
    auto placed = save.Place(FirstInstance, OuterId, Transform{});
    REQUIRE(placed);
    auto source = save.Archetype(OuterId);
    REQUIRE(source);
    const SharedPtr<const PrefabArchetype> before = source.Value().archetype;
    REQUIRE(before->NodeCount() == BodyCount + 2 * InnerCount);
    REQUIRE(before->Graphs().Size() == Graphs);
    const Guid lastNode = EntityOf(world, innerRoots[InnerCount - 1]);
    const Guid step[] = {BigSecond};
    auto late = before->FindNode(Span<const Guid>(step, 1), lastNode);
    REQUIRE(late);
    CHECK(late.Value() >= before->Graphs()[Graphs - 1].firstNode);
    const PrefabInstanceRecord* record = save.side.prefabs->FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    REQUIRE(record->nodes.Size() == before->NodeCount());
    const ObjectHandle handle = record->nodes[late.Value()];
    REQUIRE(!handle.IsNull());

    REQUIRE(SetScore(world, innerRoots[InnerCount - 1], RevisedScore));
    point(relinked);
    REQUIRE(save.Save(MakePrefabBodySaveInput(innerRoots.View()), BigInnerId));
    PrefabRebaseResult result(allocator);
    REQUIRE(RebasePrefabInstance(*save.side.sync, {}, placed.Value(), {}, result));
    CheckInPlace(result, placed.Value());
    const PrefabInstanceRecord* after = save.side.prefabs->FindInstance(placed.Value());
    REQUIRE(after != nullptr);
    CHECK(after->nodes[late.Value()] == handle);
    CHECK(ScoreOf(world, handle) == RevisedScore);
    auto secondLink = before->FindNode(Span<const Guid>(step, 1), EntityOf(world, link));
    auto secondLinked = before->FindNode(Span<const Guid>(step, 1), EntityOf(world, relinked));
    REQUIRE(secondLink && secondLinked);
    CHECK(secondLink.Value() >= before->Graphs()[Graphs - 1].firstNode);
    auto strong = world.With<world_fixture::PrefabLinkActor>(
        after->nodes[secondLink.Value()],
        [](world_fixture::PrefabLinkActor& value) noexcept { return value.strong.Handle(); });
    REQUIRE(strong);
    CHECK(!strong.Value().IsNull());
    CHECK(strong.Value() == after->nodes[secondLinked.Value()]);
}

} // namespace rocks::prefab_placement_test::in_place_file
