#include "../../GameplayDebugger/Tests/DebuggerPanel.h"
#include "../Private/Debugger/SmartObjectDebuggerCategories.h"
#include "../Private/SmartObjectsSettingsRegistration.h"
#include "SmartObjectEntranceTestSupport.h"

#include <Config/Tests/ConfigTestSupport.h>

#include <Config/ConfigContext.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <SmartObjects/SmartObjectSlotValidationFilter.generated.h>
#include <SmartObjects/SmartObjectSlotValidationFilter.h>
#include <SmartObjects/SmartObjectUserComponent.generated.h>
#include <SmartObjects/SmartObjectUserComponent.h>
#include <SmartObjects/SmartObjectsModule.h>

// 게임플레이 디버거의 SmartObject 항목 시험이다(Docs/Design/GameplayDebugger 4.4절).
namespace rocks::test {

namespace smart_object_debugger_category_tests_file {

namespace {

using namespace smart_object_test;
using gameplay_debugger_test::DebuggerPanel;
using gameplay_debugger_test::NameOf;
using Kind = GameplayDebuggerShapeKind;

constexpr usize TagsKey = 0;
constexpr usize SlotsKey = 1;
constexpr usize EntrancesKey = 2;
// 키의 상태를 쓴 줄이다.
constexpr usize KeyLine = 3;

constexpr Color OffColor(128, 128, 128);
constexpr Color FreeColor(50, 205, 50);
constexpr Color ClaimedColor(255, 215, 0);
constexpr Color OccupiedColor(255, 0, 0);
constexpr Color SlotDisabledColor(168, 168, 168);
constexpr Color ObjectDisabledColor(0, 0, 0);

const Vec3d BenchPlace(100.0, 0.0, 0.0);
constexpr StringView NoNavMeshText = "Entrances are checked without a navmesh";

struct SmartObjectPanel : DebuggerPanel {
    SmartObjectPanel() noexcept
        : DebuggerPanel(detail::SmartObjectDebuggerCategories(), "SmartObject") {
    }

    bool HasText(const Vec3d& location, StringView text) const noexcept {
        const DebugTextLabel* const label = LabelAt(location);
        return label != nullptr && report.Texts().TextOf(*label) == text;
    }

    // 자리 circle의 상태 색이다. 자리마다 원 둘이고 안쪽이 상태다.
    Color StateColor(usize slot) const noexcept {
        const GameplayDebuggerShape* const inner = Shape(Kind::Circle, slot * 2 + 1);
        return inner != nullptr ? inner->color : Color(0, 0, 0, 0);
    }

    // start에서 direction으로 가는 화살표의 색이다.
    Color ArrowColor(const Vec3d& start, const Vec3d& direction) const noexcept {
        for (const GameplayDebuggerShape& shape : report.Shapes()) {
            if (shape.kind == Kind::Arrow && shape.location == start &&
                Dot(shape.extent - start, direction) > 0.0) {
                return shape.color;
            }
        }

        return Color(0, 0, 0, 0);
    }
};

// 막힌 입구, 나가기도 하는 빈 입구가 있는 자리다. 빈 입구는 바닥에서 떨어져 있다.
struct EntrancePanelScene {
    explicit EntrancePanelScene(bool navigation) noexcept : scene(1, navigation) {
        if (!scene.scene.Ready()) {
            return;
        }

        scene.Entrance(Blocked).isExit = false;
        scene.Entrance(Clear);
        ready = scene.Open() && (!navigation || scene.BuildNavMesh()) &&
                !scene.Block(Blocked + Vec3d(0.0, 0.0, 100.0), Vec3d(20.0, 20.0, 50.0)).IsNull() &&
                scene.Settle();
        panel.Press(World(), {}, EntrancesKey);
    }

    rocks::World& World() noexcept {
        return *scene.scene.world;
    }

    void Collect(ObjectHandle target) noexcept {
        panel.Collect(World(), target);
    }

    bool ShowsNoNavMesh() const noexcept {
        return panel.FindLine(NoNavMeshText) != panel.LineCount();
    }

    static constexpr Vec3d Blocked{200.0, 0.0, 0.0};
    static constexpr Vec3d Clear{-200.0, 0.0, 25.0};
    static constexpr Vec3d Forward{1.0, 0.0, 0.0};

    EntranceScene scene;
    SmartObjectPanel panel;
    bool ready = false;
};

} // namespace

TEST(SmartObjectDebugger_ListsCounts) {
    WorldScene scene;
    ObjectHandle seat;
    REQUIRE(scene.Open() && !scene.Seat(Vec3d(300.0, 0.0, 0.0), seat).IsNull());
    REQUIRE(scene.Put(BenchPlace).IsSet());
    REQUIRE(scene.Objects().SetEnabled(scene.Put(), false));
    SmartObjectPanel panel;
    panel.Collect(*scene.world, {});
    REQUIRE(panel.LineCount() == KeyLine + 1);
    CHECK(panel.Says(0, "Collection entries: 0"));
    CHECK(panel.Says(1, "Objects (enabled / disabled): 2 / 1"));
    CHECK(panel.Says(2, "Registered components: 1"));
    CHECK(panel.Says(KeyLine, "[Shift+I] Tags  [Shift+O] Slots  [Shift+P] Entrances"));

    // 자리의 상세를 켜기 전에는 객체마다 상자 하나다.
    CHECK(panel.report.Shapes().Size() == 3 && panel.CountShapes(Kind::Box) == 3);
    const GameplayDebuggerShape* const box = panel.Shape(Kind::Box, 1);
    REQUIRE(box != nullptr);
    CHECK(box->location == BenchPlace && box->extent == Vec3d(50.0, 50.0, 50.0));
}

TEST(SmartObjectDebugger_TellsWhenTheWorldHasNone) {
    WorldScene scene(1, WorldKind::Preview);
    REQUIRE(scene.Ready());
    SmartObjectPanel panel;
    panel.Collect(*scene.world, {});
    CHECK(panel.LineCount() == 1 && panel.Says(0, "This world has no smart objects"));
}

// 뒤에 있는 것과 5,000cm보다 먼 것은 그리지 않는다.
TEST(SmartObjectDebugger_DrawsWhatIsInView) {
    WorldScene scene;
    REQUIRE(scene.Open());
    REQUIRE(scene.Put(BenchPlace).IsSet() && scene.Put(Vec3d(-100.0, 0.0, 0.0)).IsSet() &&
            scene.Put(Vec3d(4000.0, 0.0, 0.0)).IsSet() &&
            scene.Put(Vec3d(5100.0, 0.0, 0.0)).IsSet());
    SmartObjectPanel panel;
    panel.Collect(*scene.world, {});
    CHECK(panel.Says(1, "Objects (enabled / disabled): 4 / 0"));
    CHECK(panel.CountShapes(Kind::Box) == 2);

    // 자리마다 따로 본다.
    panel.Press(*scene.world, {}, SlotsKey);
    panel.Collect(*scene.world, {});
    CHECK(panel.CountShapes(Kind::Box) == 0 && panel.CountShapes(Kind::Circle) == 4);
}

TEST(SmartObjectDebugger_DistanceIsASetting) {
    rocks::test::config::ConfigFixture settings;
    rocks::config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterSmartObjectsTypes(settings.registration));
    REQUIRE(RegisterSmartObjectSettings(context));
    REQUIRE(context.AddAssignment(rocks::config::ConfigLayer::Session, "test",
                                  "smart_object.debugger_distance", "500"));
    REQUIRE(context.Sync() && context.CompleteStartup());
    WorldScene scene;
    REQUIRE(scene.Open() && scene.Put(BenchPlace).IsSet() &&
            scene.Put(Vec3d(600.0, 0.0, 0.0)).IsSet());
    SmartObjectPanel panel;
    panel.Collect(*scene.world, {});
    CHECK(panel.CountShapes(Kind::Box) == 1);
}

TEST(SmartObjectDebugger_ColorsSlotStates) {
    WorldScene scene(4);
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle bench = scene.Put(BenchPlace);
    REQUIRE(scene.Claim(SlotAt(bench, 1)).IsSet() && scene.Occupy(scene.Claim(SlotAt(bench, 2))) &&
            objects.SetSlotEnabled(SlotAt(bench, 3), false));
    SmartObjectPanel panel;
    panel.Press(*scene.world, {}, SlotsKey);
    panel.Collect(*scene.world, {});
    CHECK(panel.RunColor(KeyLine, "Slots") == Color::Green());
    CHECK(panel.RunColor(KeyLine, "Tags") == OffColor);
    REQUIRE(panel.CountShapes(Kind::Circle) == 8 && panel.CountShapes(Kind::Arrow) == 4);
    CHECK(panel.StateColor(0) == FreeColor && panel.StateColor(1) == ClaimedColor);
    CHECK(panel.StateColor(2) == OccupiedColor && panel.StateColor(3) == SlotDisabledColor);
    const Vec3d center = BenchPlace + Vec3d(0.0, 0.0, 2.0);
    CHECK(panel.Shape(Kind::Circle, 0)->location == center);
    CHECK(panel.ArrowColor(center, Vec3d(1.0, 0.0, 0.0)) == Color::Yellow());
    CHECK(panel.report.Texts().Labels().IsEmpty());

    // 꺼진 객체의 자리는 상태와 관계없이 검고, 끈 까닭이 뜬다.
    REQUIRE(objects.SetEnabledForReason(bench, scene.Tag("Why.A"), false) &&
            objects.SetEnabled(bench, false));
    panel.Collect(*scene.world, {});
    for (usize slot = 0; slot < 4; ++slot) {
        CHECK(panel.StateColor(slot) == ObjectDisabledColor);
    }

    CHECK(panel.report.Texts().Labels().Size() == 1);
    CHECK(panel.HasText(BenchPlace, "Disabled: SmartObject.EnabledReason.Gameplay, Why.A"));
}

TEST(SmartObjectDebugger_ShowsTags) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle bench = scene.Put(BenchPlace);
    REQUIRE(objects.AddTag(bench, scene.Tag("Sit.Bench")) &&
            objects.AddTag(bench, scene.Tag("Guard")) &&
            objects.AddSlotTag(SlotAt(bench, 0), scene.Tag("Player")));
    SmartObjectPanel panel;
    panel.Collect(*scene.world, {});
    CHECK(panel.report.Texts().Labels().IsEmpty());

    // 자리의 태그는 자리의 상세를 켜야 보인다.
    panel.Press(*scene.world, {}, TagsKey);
    panel.Collect(*scene.world, {});
    CHECK(panel.CountShapes(Kind::Box) == 1 && panel.report.Texts().Labels().Size() == 1);
    CHECK(panel.HasText(BenchPlace, "Tags: Guard, Sit.Bench"));
    panel.Press(*scene.world, {}, SlotsKey);
    panel.Collect(*scene.world, {});
    CHECK(panel.report.Texts().Labels().Size() == 2);
    CHECK(panel.HasText(BenchPlace + Vec3d(0.0, 0.0, 2.0), "Player"));

    // 까닭과 한 글자에 뜬다.
    REQUIRE(objects.SetEnabledForReason(bench, scene.Tag("Why.A"), false));
    panel.Collect(*scene.world, {});
    CHECK(panel.HasText(BenchPlace, "Disabled: Why.A  Tags: Guard, Sit.Bench"));
}

TEST(SmartObjectDebugger_LinksSlotsToTheirUsers) {
    WorldScene scene(2);
    REQUIRE(scene.Open());
    const Vec3d userPlace(300.0, 50.0, 0.0);
    ObjectHandle seat;
    const ObjectHandle user = scene.Seat(userPlace, seat);
    REQUIRE(!user.IsNull());
    const SmartObjectHandle bench = scene.Put(BenchPlace);
    // 둘째 자리의 사용자는 Actor가 아니다.
    REQUIRE(scene.Objects().ClaimSlot(SlotAt(bench, 0), SmartObjectClaimPriority::Normal,
                                      scene.User(user)) &&
            scene.Objects().ClaimSlot(SlotAt(bench, 1), SmartObjectClaimPriority::Normal,
                                      scene.Data(1)));
    SmartObjectPanel panel;
    panel.Press(*scene.world, {}, SlotsKey);
    panel.Collect(*scene.world, {});
    REQUIRE(panel.CountShapes(Kind::Segment) == 1);
    const GameplayDebuggerShape& link = *panel.Shape(Kind::Segment, 0);
    CHECK(link.location == BenchPlace + Vec3d(0.0, 0.0, 2.0) && link.extent == userPlace);
    CHECK(panel.HasText((link.location + link.extent) * 0.5, NameOf(*scene.world, user).View()));

    // 없어진 Actor로는 잇지 않는다.
    REQUIRE(scene.world->DestroyActor(user) && scene.Frame());
    panel.Collect(*scene.world, {});
    CHECK(panel.CountShapes(Kind::Segment) == 0);
}

// 입구는 자리의 상세에 딸려 보인다.
TEST(SmartObjectDebugger_EntrancesNeedTheSlots) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectPanel panel;
    const auto shows = [&](bool slots, bool entrances) noexcept {
        panel.Collect(*scene.world, {});
        return panel.RunColor(KeyLine, "Slots") == (slots ? Color::Green() : OffColor) &&
               panel.RunColor(KeyLine, "Entrances") == (entrances ? Color::Green() : OffColor);
    };
    CHECK(shows(false, false));
    panel.Press(*scene.world, {}, EntrancesKey);
    CHECK(shows(true, true));
    panel.Press(*scene.world, {}, EntrancesKey);
    CHECK(shows(true, false));
    panel.Press(*scene.world, {}, EntrancesKey);
    panel.Press(*scene.world, {}, SlotsKey);
    CHECK(shows(false, false));
    panel.Press(*scene.world, {}, SlotsKey);
    CHECK(shows(true, false));
}

// navmesh가 없는 World와 크기를 모르는 대상에서도 로그 없이 확인한다.
TEST(SmartObjectDebugger_ChecksEntrances) {
    using Scene = EntrancePanelScene;
    Scene entrances(false);
    REQUIRE(entrances.ready);
    const auto plain = entrances.World().SpawnActor<Actor>();
    REQUIRE(plain.IsOk());
    ConditionLogs logs;
    const ObjectHandle targets[] = {ObjectHandle(), plain.Value()};
    for (const ObjectHandle target : targets) {
        entrances.Collect(target);
        CHECK(entrances.ShowsNoNavMesh());
        const SmartObjectPanel& panel = entrances.panel;
        // 자리의 화살표 하나와 입구의 셋이다.
        CHECK(panel.CountShapes(Kind::Arrow) == 4);
        CHECK(panel.ArrowColor(Scene::Blocked, Scene::Forward) == OccupiedColor);
        CHECK(panel.ArrowColor(Scene::Clear, Scene::Forward) == FreeColor);
        CHECK(panel.ArrowColor(Scene::Clear, -Scene::Forward) == FreeColor);
        // 떠 있는 입구는 바닥에 맞춘 위치와 잇는다. 들어갈 때와 나올 때 하나씩이다.
        CHECK(panel.CountShapes(Kind::Segment) == 2);
        const GameplayDebuggerShape* const drop = panel.Shape(Kind::Segment, 0);
        CHECK(drop != nullptr && drop->location == Scene::Clear && drop->extent.z < Scene::Clear.z);
    }

    CHECK(logs.Total() == 0);
}

// 쓸 수 없는 filter는 입구마다가 아니라 한 번 알린다. 모을 때마다 다시 묻지도 않는다.
TEST(SmartObjectDebugger_TellsWhenEntrancesCannotBeChecked) {
    using Scene = EntrancePanelScene;
    constexpr StringView FailureText = "Entrances can't be checked; the log has the reason";
    Scene entrances(false);
    REQUIRE(entrances.ready);
    World& world = entrances.World();
    const auto user = world.SpawnActor<Actor>();
    REQUIRE(user.IsOk());
    const auto component = world.AddComponent<SmartObjectUserComponent>(user.Value());
    REQUIRE(component.IsOk());
    const auto choose = [&](ClassRef<SmartObjectSlotValidationFilter> filter) noexcept {
        return world
            .With<SmartObjectUserComponent>(
                component.Value(),
                [&](SmartObjectUserComponent& value) noexcept { value.validationFilter = filter; })
            .IsOk();
    };
    REQUIRE(choose(ClassRef<SmartObjectSlotValidationFilter>(TypeIdOf<Actor>())));
    ConditionLogs logs;
    SmartObjectPanel& panel = entrances.panel;
    for (int collected = 0; collected < 2; ++collected) {
        entrances.Collect(user.Value());
        CHECK(panel.FindLine(FailureText) != panel.LineCount());
        // 자리의 화살표만 남는다.
        CHECK(panel.CountShapes(Kind::Arrow) == 1);
    }

    CHECK(logs.Total() == 1);
    // 고친 뒤에는 키를 다시 눌러 본다.
    REQUIRE(choose({}));
    panel.Press(world, user.Value(), EntrancesKey);
    panel.Press(world, user.Value(), EntrancesKey);
    entrances.Collect(user.Value());
    CHECK(panel.FindLine(FailureText) == panel.LineCount());
    CHECK(panel.CountShapes(Kind::Arrow) == 4 && logs.Total() == 1);
}

TEST(SmartObjectDebugger_ChecksEntrancesOnTheNavMesh) {
    using Scene = EntrancePanelScene;
    Scene entrances(true);
    REQUIRE(entrances.ready);
    const auto character = entrances.World().SpawnActor<Character>(SpawnParams::At(
        Transform(Quatd::Identity(), Vec3d(0.0, -300.0, 200.0), Vec3d(1.0, 1.0, 1.0))));
    const auto plain = entrances.World().SpawnActor<Actor>();
    REQUIRE(character.IsOk() && plain.IsOk());
    ConditionLogs logs;
    const ObjectHandle targets[] = {ObjectHandle(), character.Value(), plain.Value()};
    for (const ObjectHandle target : targets) {
        entrances.Collect(target);
        CHECK(!entrances.ShowsNoNavMesh());
        CHECK(entrances.panel.ArrowColor(Scene::Blocked, Scene::Forward) == OccupiedColor);
        CHECK(entrances.panel.ArrowColor(Scene::Clear, Scene::Forward) == FreeColor);
    }

    CHECK(logs.Total() == 0);
}

} // namespace smart_object_debugger_category_tests_file
} // namespace rocks::test
