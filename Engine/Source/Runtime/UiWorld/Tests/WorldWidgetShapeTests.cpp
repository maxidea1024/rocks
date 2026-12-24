#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/SizeBoxWidget.generated.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <World/Actor.generated.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>

// 월드 위젯의 충돌·크기·면 시험이다(Docs/Design/UiToolkit 53.11.3절): World 질의가 맞힌 자리와 위젯
// 좌표, 피벗·크기·배율·공간을 바꾼 뒤의 상자, 원하는 크기, 원통, 클래스로 만들기.

namespace rocks::ui {

namespace world_widget_shape_tests_file {

constexpr double ShapeTraceReach = 500.0;
constexpr float ShapeTolerance = 0.01f;
constexpr double ShapeStepSeconds = 1.0 / 60.0;

bool NearPoint(Vec2 value, Vec2 expected) noexcept {
    return math::Abs(value.x - expected.x) <= ShapeTolerance &&
           math::Abs(value.y - expected.y) <= ShapeTolerance;
}

// 물리가 있는 World와 원점에 놓인 위젯 컴포넌트 하나다(그리기 크기 40 × 20).
struct WidgetShapeBench {
    WidgetShapeBench() noexcept : types(allocator), modules(types, allocator) {
        if (!RegisterUiWorldTypes(modules)) {
            return;
        }

        const WorldSubsystemType subsystems[] = {PhysicsWorldSubsystem::Type()};
        WorldDesc desc;
        desc.name = "WorldWidgetShapeTests";
        desc.context = {0x574944, 3};
        desc.timeStep = {ShapeStepSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize() || !made.Value()->BeginPlay()) {
            return;
        }

        world = Move(made.Value());
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return;
        }

        auto added = world->AddComponent<WorldWidgetComponent>(actor.Value());
        if (!added) {
            return;
        }

        component = added.Value();
        ready = Edit(
            [](WorldWidgetComponent& widget) noexcept { return widget.SetDrawSize({40, 20}); });
    }

    ~WidgetShapeBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    template <typename Change>
    bool Edit(Change&& change) noexcept {
        return world->With<WorldWidgetComponent>(component, change).IsOk();
    }

    // (x, y, z)에서 direction(±1)으로 X축을 따라 쏜 광선이 위젯을 맞힌 위젯 좌표다.
    bool Hit(double y, double z, Vec2& local, double direction = -1) noexcept {
        const Vec3d start(-direction * ShapeTraceReach, y, z);
        const Vec3d end(direction * ShapeTraceReach, y, z);
        HitResult hit;
        if (!LineTraceFirst(*world, start, end,
                            QueryFilter::ByChannel(CollisionChannel::Visibility), {}, hit) ||
            hit.component != component) {
            return false;
        }

        return Edit([&](WorldWidgetComponent& widget) noexcept {
            auto point = widget.RayToLocal(start, end - start);
            if (!point) {
                return Result<void>::Failure(point.Error());
            }

            local = point.Value();
            return Result<void>::Success();
        });
    }

    bool Hits(double y, double z) noexcept {
        Vec2 ignored;
        return Hit(y, z, ignored);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    ObjectHandle component;
    bool ready = false;
};

TEST(UiWorld_WidgetBodyFollowsSizePivotScaleAndSpace) {
    WidgetShapeBench bench;
    REQUIRE(bench.ready);
    Vec2 local;
    REQUIRE(bench.Hit(5, 3, local));
    CHECK(NearPoint(local, {15, 7}));
    CHECK(!bench.Hits(21, 0));
    CHECK(!bench.Hits(0, 11));

    // 피벗이 왼쪽 위면 면은 -Y·-Z 쪽에만 있다.
    REQUIRE(
        bench.Edit([](WorldWidgetComponent& widget) noexcept { return widget.SetPivot({0, 0}); }));
    CHECK(!bench.Hits(5, 3));
    REQUIRE(bench.Hit(-5, -3, local));
    CHECK(NearPoint(local, {5, 3}));

    REQUIRE(bench.Edit(
        [](WorldWidgetComponent& widget) noexcept { return widget.SetPivot({0.5f, 0.5f}); }));
    REQUIRE(bench.Edit(
        [](WorldWidgetComponent& widget) noexcept { return widget.SetDrawSize({100, 20}); }));
    REQUIRE(bench.Hit(45, 0, local));
    CHECK(NearPoint(local, {5, 10}));

    REQUIRE(bench.Edit(
        [](WorldWidgetComponent& widget) noexcept { return widget.SetRelativeScale({1, 2, 1}); }));
    REQUIRE(bench.Hit(90, 0, local));
    CHECK(NearPoint(local, {5, 10}));

    // 화면 공간에는 충돌이 없고, 되돌리면 다시 생긴다.
    REQUIRE(bench.Edit([](WorldWidgetComponent& widget) noexcept {
        widget.SetScreenSpace(true);
        return Result<void>::Success();
    }));
    CHECK(!bench.Hits(0, 0));
    REQUIRE(bench.Edit([](WorldWidgetComponent& widget) noexcept {
        widget.SetScreenSpace(false);
        return Result<void>::Success();
    }));
    CHECK(bench.Hits(0, 0));
}

// 180도 원통이면 상자 너비는 지름이고, 좌표는 호의 길이를 따라간다. 앞과 뒤에서 쏜 광선이 같은
// 자리를 맞히면 좌표도 같다.
TEST(UiWorld_CylinderWidgetMapsTheArcLength) {
    WidgetShapeBench bench;
    REQUIRE(bench.ready);
    constexpr double Width = 400.0;
    const double radius = Width / math::Pi<double>;
    REQUIRE(bench.Edit([](WorldWidgetComponent& widget) noexcept {
        widget.SetGeometryMode(WidgetGeometryMode::Cylinder);
        return widget.SetDrawSize({static_cast<float>(Width), 20});
    }));
    CHECK(bench.Hits(radius - 1, 0));
    CHECK(!bench.Hits(radius + 1, 0));

    Vec2 local;
    REQUIRE(bench.Hit(0, 4, local));
    CHECK(NearPoint(local, {static_cast<float>(Width * 0.5), 6}));
    // 오른쪽(-Y) 45도 자리는 호의 3/4 지점이다.
    const double side = -radius * math::Sin(math::DegreesToRadians(45.0));
    REQUIRE(bench.Hit(side, 0, local));
    CHECK(NearPoint(local, {static_cast<float>(Width * 0.75), 10}));
    Vec2 behind;
    REQUIRE(bench.Hit(side, 0, behind, 1));
    CHECK(NearPoint(behind, local));

    // 각이 작으면 현도 짧아지고, 범위 밖 각은 받지 않는다.
    REQUIRE(bench.Edit([](WorldWidgetComponent& widget) noexcept {
        CHECK(widget.SetCylinderArcAngle(0.5f).Error() == ErrorCode::InvalidArgument);
        CHECK(widget.SetCylinderArcAngle(181).Error() == ErrorCode::InvalidArgument);
        return widget.SetCylinderArcAngle(90);
    }));
    const double wide = Width / math::DegreesToRadians(90.0);
    const double halfChord = wide * math::Sin(math::DegreesToRadians(45.0));
    CHECK(bench.Hits(halfChord - 1, 0));
    CHECK(!bench.Hits(halfChord + 1, 0));
    REQUIRE(bench.Hit(0, 0, local));
    CHECK(NearPoint(local, {static_cast<float>(Width * 0.5), 10}));
}

// 시작할 때 클래스로 위젯을 만들고, 이미 있는 위젯은 바꾸지 않는다. 원하는 크기를 쓰면 배치가 충돌
// 크기를 정한다.
TEST(UiWorld_WidgetClassAndDesiredSize) {
    WidgetShapeBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.world->Tick(ShapeStepSeconds));
    ObjectHandle first;
    REQUIRE(bench.Edit([&](WorldWidgetComponent& widget) noexcept {
        CHECK(widget.GetWidget().IsNull());
        auto set = widget.SetWidgetClass(ClassRef<UserWidget>::Of<UserWidget>());
        first = widget.GetWidget();
        return set;
    }));
    REQUIRE(!first.IsNull());
    REQUIRE(bench.Edit([&](WorldWidgetComponent& widget) noexcept {
        auto set = widget.SetWidgetClass(ClassRef<UserWidget>::Of<UserWidget>());
        CHECK(widget.GetWidget() == first);
        return set;
    }));

    auto& objects = bench.world->Objects();
    const auto access = bench.world->Access();
    ObjectAccessScope scope(access);
    ObjectHandle box;
    {
        auto user = objects.ResolveForWrite<UserWidget>(access, first);
        REQUIRE(user);
        auto tree = objects.ResolveForWrite<WidgetTree>(access, user.Value().Get().Value()->Tree());
        REQUIRE(tree);
        auto made = tree.Value().Get().Value()->ConstructWidget(
            objects, GeneratedType<SizeBoxWidget>::Id(), "Box");
        REQUIRE(made);
        box = made.Value().Handle();
        REQUIRE(tree.Value().Get().Value()->SetRoot(objects, box));
        auto size = objects.ResolveForWrite<SizeBoxWidget>(access, box);
        REQUIRE(size);
        REQUIRE(size.Value().Get().Value()->SetWidthOverride(60.4f));
        REQUIRE(size.Value().Get().Value()->SetHeightOverride(30.6f));
    }

    REQUIRE(bench.Edit([](WorldWidgetComponent& widget) noexcept {
        widget.SetDrawAtDesiredSize(true);
        auto prepared = widget.PrepareWindow();
        CHECK(widget.CurrentDrawSize() == Vec2(60, 31));
        return prepared;
    }));
    CHECK(bench.Hits(29, 0));
    CHECK(!bench.Hits(31, 0));

    // 원하는 크기가 0이면 충돌도 없다.
    {
        auto size = objects.ResolveForWrite<SizeBoxWidget>(access, box);
        REQUIRE(size);
        REQUIRE(size.Value().Get().Value()->SetWidthOverride(0));
    }

    REQUIRE(bench.Edit([](WorldWidgetComponent& widget) noexcept {
        auto prepared = widget.PrepareWindow();
        CHECK(widget.CurrentDrawSize() == Vec2());
        return prepared;
    }));
    CHECK(!bench.Hits(0, 0));
    REQUIRE(bench.Edit([](WorldWidgetComponent& widget) noexcept {
        widget.SetDrawAtDesiredSize(false);
        return widget.SetWidget({});
    }));
    CHECK(bench.Hits(19, 0));
}

} // namespace world_widget_shape_tests_file

} // namespace rocks::ui
