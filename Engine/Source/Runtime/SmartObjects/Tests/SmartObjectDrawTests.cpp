#include "SmartObjectDrawTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Math/Rotator.h>
#include <SmartObjects/SmartObjectCollectionComponent.generated.h>
#include <SmartObjects/SmartObjectCollectionComponent.h>

#if ROCKS_WITH_EDITOR_DATA && ROCKS_DEBUG_DRAWING

// 자리, 등록한 객체, 모음의 그림이다(Docs/Design/SmartObject 8.3·8.4절).
namespace rocks::test {

namespace smart_object_draw_tests_file {

namespace {

using namespace smart_object_test;

constexpr Color DisabledColor(192, 192, 192);
constexpr Color EntryColor(243, 156, 18);
constexpr float BoxSlotSize = 50.0f;
const Vec3d BenchPlace(300.0, 20.0, 5.0);
const Vec3d OtherPlace(-700.0, 0.0, 0.0);

template <class Function>
bool OnDrawer(World& world, ObjectHandle drawer, Function&& function) noexcept {
    return world.With<SmartObjectDrawComponent>(drawer, Forward<Function>(function)).IsOk();
}

} // namespace

// --- 자리 ---

TEST(SmartObjectDraw_CircleAndBoxSlots) {
    DrawScene scene(2);
    REQUIRE(scene.Ready());
    // 둘째 자리는 오른쪽(+Y)을 본다.
    SmartObjectSlotDefinition& second = scene.SlotData(1);
    second.debugColor = Color::Red();
    second.debugShape = SmartObjectSlotShape::Rectangle;
    second.debugSize = BoxSlotSize;
    second.rotation = Rotator<double>(0.0, 90.0, 0.0);
    ObjectHandle seat;
    const ObjectHandle actor = scene.Seat(BenchPlace, seat);
    REQUIRE(!actor.IsNull() && !AddDrawer(*scene.world, actor).IsNull());
    Select(*scene.world, seat);

    // 원기둥은 자리의 위아래로 100cm이고, 화살표는 앞으로 크기의 두 배다.
    const DrawnLines circle = scene.Lines(Color::Yellow());
    CHECK(circle.count == LinesPerCircleSlot);
    CHECK(Near(circle.min, BenchPlace + Vec3d(-40.0, -40.0, -100.0)));
    CHECK(Near(circle.max, BenchPlace + Vec3d(80.0, 40.0, 100.0)));

    // 상자는 자리에서 위로 100cm다.
    const Vec3d center = BenchPlace + Vec3d(WorldScene::SlotSpacing, 0.0, 0.0);
    const DrawnLines box = scene.Lines(Color::Red());
    CHECK(box.count == LinesPerBoxSlot);
    CHECK(Near(box.min, center + Vec3d(-50.0, -50.0, 0.0)));
    CHECK(Near(box.max, center + Vec3d(50.0, 100.0, 100.0)));
    CHECK(scene.Count() == circle.count + box.count);
}

// 원기둥은 월드의 위쪽을 따르고 상자는 자리를 따라 기운다.
TEST(SmartObjectDraw_TiltedSlots) {
    DrawScene scene(2);
    REQUIRE(scene.Ready());
    SmartObjectSlotDefinition& second = scene.SlotData(1);
    second.offset = Vec3d{};
    second.debugColor = Color::Red();
    second.debugShape = SmartObjectSlotShape::Rectangle;
    ObjectHandle seat;
    const ObjectHandle actor = scene.Seat(Vec3d{}, seat);
    REQUIRE(!actor.IsNull() && !AddDrawer(*scene.world, actor).IsNull());
    // 앞이 위를 본다.
    REQUIRE(scene.On(seat, [](SmartObjectComponent& value) noexcept {
        return value.SetRelativeRotation(Rotator<double>(90.0, 0.0, 0.0).ToQuaternion()).IsOk();
    }));
    Select(*scene.world, seat);
    const DrawnLines circle = scene.Lines(Color::Yellow());
    CHECK(Near(circle.min, Vec3d(-40.0, -40.0, -100.0)));
    CHECK(Near(circle.max, Vec3d(40.0, 40.0, 100.0)));

    // 상자의 위(+Z)는 뒤(-X)로 눕는다.
    const DrawnLines box = scene.Lines(Color::Red());
    CHECK(box.count == LinesPerBoxSlot);
    CHECK(math::Abs(box.min.x + 100.0) < DrawTolerance && box.max.x < ArrowHeadReach);
    CHECK(math::Abs(box.min.y + 40.0) < DrawTolerance &&
          math::Abs(box.max.y - 40.0) < DrawTolerance);
    CHECK(math::Abs(box.min.z + 40.0) < DrawTolerance &&
          math::Abs(box.max.z - 80.0) < DrawTolerance);
}

TEST(SmartObjectDraw_DisabledSlotIsGrey) {
    DrawScene scene(2);
    REQUIRE(scene.Ready());
    scene.SlotData(1).enabled = false;
    scene.SlotData(1).debugColor = Color::Red();
    ObjectHandle seat;
    const ObjectHandle actor = scene.Seat(Vec3d{}, seat);
    REQUIRE(!actor.IsNull() && !AddDrawer(*scene.world, actor).IsNull());
    Select(*scene.world, seat);
    CHECK(scene.Lines(Color::Yellow()).count == LinesPerCircleSlot);
    CHECK(scene.Lines(DisabledColor).count == LinesPerCircleSlot);
    CHECK(scene.Lines(Color::Red()).count == 0);
}

TEST(SmartObjectDraw_FollowsTheEditorSelection) {
    DrawScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seat;
    ObjectHandle other;
    const ObjectHandle actor = scene.Seat(Vec3d{}, seat);
    REQUIRE(!actor.IsNull() && !scene.Seat(OtherPlace, other).IsNull());
    const ObjectHandle drawer = AddDrawer(*scene.world, actor);
    REQUIRE(!drawer.IsNull());
    CHECK(scene.Count() == 0);
    Select(*scene.world, other);
    CHECK(scene.Count() == 0);
    // 같은 Actor의 어느 component를 골라도 된다.
    Select(*scene.world, drawer);
    CHECK(scene.Count() == LinesPerCircleSlot);
    Select(*scene.world, drawer, false);
    CHECK(scene.Count() == 0);
    REQUIRE(OnDrawer(*scene.world, drawer, [](SmartObjectDrawComponent& value) noexcept {
        value.drawOnlyWhenSelected = false;
    }));
    CHECK(scene.Count() == LinesPerCircleSlot);
}

// 편집기 전용이라 게임 World에는 붙일 수 없다.
TEST(SmartObjectDraw_GameWorldRefuses) {
    DrawScene scene(1, WorldKind::Game);
    REQUIRE(scene.Open());
    ObjectHandle seat;
    const ObjectHandle actor = scene.Seat(Vec3d{}, seat);
    REQUIRE(!actor.IsNull());
    CHECK(scene.world->AddComponent<SmartObjectDrawComponent>(actor).Error() ==
          ErrorCode::Unsupported);
    CHECK(scene.Count() == 0);
}

// 늘 그리게 해도 숨긴 동안은 그리지 않는다.
TEST(SmartObjectDraw_HiddenDrawsNothing) {
    DrawScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seat;
    const ObjectHandle actor = scene.Seat(Vec3d{}, seat);
    REQUIRE(!actor.IsNull());
    const ObjectHandle drawer = AddDrawer(*scene.world, actor);
    REQUIRE(!drawer.IsNull());
    REQUIRE(OnDrawer(*scene.world, drawer, [](SmartObjectDrawComponent& value) noexcept {
        value.drawOnlyWhenSelected = false;
        value.SetVisibility(false);
    }));
    CHECK(scene.Count() == 0);
    REQUIRE(OnDrawer(*scene.world, drawer,
                     [](SmartObjectDrawComponent& value) noexcept { value.SetVisibility(true); }));
    CHECK(scene.Count() == LinesPerCircleSlot);
}

TEST(SmartObjectDraw_EveryComponentOfTheActor) {
    DrawScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seat;
    const ObjectHandle actor = scene.Seat(Vec3d{}, seat);
    REQUIRE(!actor.IsNull());
    const ObjectHandle drawer = AddDrawer(*scene.world, actor);
    auto added = scene.world->AddComponent<SmartObjectComponent>(actor);
    REQUIRE(!drawer.IsNull() && added);
    Select(*scene.world, seat);
    // 정의가 없는 component는 그릴 것이 없다.
    CHECK(scene.Count() == LinesPerCircleSlot);
    REQUIRE(scene.On(added.Value(), [&](SmartObjectComponent& value) noexcept {
        return value.SetRelativeLocation(OtherPlace).IsOk() &&
               value.SetDefinition(scene.Shape()).IsOk();
    }));
    CHECK(scene.Count() == 2 * LinesPerCircleSlot);
    CHECK(Near(scene.Lines(Color::Yellow()).min, OtherPlace + Vec3d(-40.0, -40.0, -100.0)));

    // 없앤 component는 그리지 않는다.
    REQUIRE(scene.world->DestroyComponent(drawer) && scene.world->Settle());
    CHECK(scene.Count() == 0);
}

// 돌지 않는 편집 World에서도 정의를 읽고, 다시 저장하면 그림이 바뀐다.
TEST(SmartObjectDraw_FollowsTheSavedDefinition) {
    const SeatVersion next(2);
    EditorAssetScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seat;
    const ObjectHandle actor = scene.Put(1, BenchPlace, seat);
    REQUIRE(!actor.IsNull() && !AddDrawer(*scene.world, actor).IsNull());
    Select(*scene.world, seat);
    CHECK(LineCount(*scene.world) == 0);
    REQUIRE(scene.Settle());
    CHECK(LineCount(*scene.world) == LinesPerCircleSlot);
    REQUIRE(scene.Refresh(next));
    CHECK(LineCount(*scene.world) == 2 * LinesPerCircleSlot);
    CHECK(scene.logs.Total() == 0);
}

// --- 등록한 객체 ---

TEST(SmartObjectDraw_BoundsOfRegisteredObjects) {
    SmartObjectConsole console;
    DrawScene scene(1, WorldKind::Game, &console.context);
    REQUIRE(scene.Open());
    ObjectHandle seat;
    REQUIRE(!scene.Seat(BenchPlace, seat).IsNull());
    CHECK(scene.Count() == 0);
    console.Set("smart_object.draw true");
    // 자리 하나의 상자는 40·40·90이다.
    DrawnLines box = scene.Lines(Color::Blue());
    CHECK(box.count == LinesPerBox && Near(box.min, BenchPlace - Vec3d(40.0, 40.0, 90.0)) &&
          Near(box.max, BenchPlace + Vec3d(40.0, 40.0, 90.0)));

    // 꺼진 객체도 그린다. 옮긴 것은 다음 Tick을 기다리지 않는다.
    REQUIRE(scene.Objects().SetEnabled(scene.ObjectOf(seat), false) &&
            scene.Place(seat, OtherPlace));
    box = scene.Lines(Color::Blue());
    CHECK(box.count == LinesPerBox && Near(box.max, OtherPlace + Vec3d(40.0, 40.0, 90.0)));
    const SmartObjectHandle loose = scene.Put();
    CHECK(scene.Count() == 2 * LinesPerBox);
    REQUIRE(scene.Objects().Destroy(loose));
    CHECK(scene.Count() == LinesPerBox);
    console.Set("smart_object.draw false");
    CHECK(scene.Count() == 0);
}

TEST(SmartObjectDraw_BoundsNeedARunningEditorWorld) {
    SmartObjectConsole console;
    DrawScene scene(1, WorldKind::Editor, &console.context);
    REQUIRE(scene.Ready());
    ObjectHandle seat;
    REQUIRE(!scene.Seat(BenchPlace, seat).IsNull());
    console.Set("smart_object.draw true");
    CHECK(scene.Count() == 0);
    REQUIRE(scene.Objects().StartInEditor());
    CHECK(scene.Lines(Color::Blue()).count == LinesPerBox);
    REQUIRE(scene.Objects().StopInEditor());
    CHECK(scene.Count() == 0);
}

// --- 모음 ---

TEST(SmartObjectDraw_ArrowsToCollectionEntries) {
    EditorAssetScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seats[2];
    ObjectHandle collection;
    REQUIRE(scene.PutCollection(collection));
    Select(*scene.world, collection);
    CHECK(LineCount(*scene.world) == 0);
    REQUIRE(!scene.Put(1, BenchPlace, seats[0]).IsNull() &&
            !scene.Put(2, OtherPlace, seats[1]).IsNull());
    // 저장해야 목록에 든다.
    CHECK(LineCount(*scene.world) == 0);
    REQUIRE(scene.world->NotifyLevelSaving(scene.level) && scene.Settle());
    const DrawnLines arrows = LinesOf(*scene.world, EntryColor);
    CHECK(arrows.count == 2 * LinesPerArrow && LineCount(*scene.world) == arrows.count);
    CHECK(math::Abs(arrows.min.x - OtherPlace.x) < DrawTolerance &&
          math::Abs(arrows.max.x - BenchPlace.x) < DrawTolerance);

    Select(*scene.world, collection, false);
    CHECK(LineCount(*scene.world) == 0);
    Select(*scene.world, collection);
    REQUIRE(scene.world->With<SmartObjectCollectionComponent>(
        collection,
        [](SmartObjectCollectionComponent& value) noexcept { value.drawEntries = false; }));
    CHECK(LineCount(*scene.world) == 0);
}

} // namespace smart_object_draw_tests_file

} // namespace rocks::test

#endif
