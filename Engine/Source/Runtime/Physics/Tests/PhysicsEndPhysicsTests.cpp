// Physics 모듈 PH9c end physics 콜백 시험이다(Docs/Design/PhysicsModule 9.4절 PMD31):
// SetEndPhysicsCallback으로 등록한 컴포넌트가 PhysicsResults 끝(결과 반영 뒤)에 OnEndPhysics를
// 등록 순서대로 받고, 콜백 안의 등록·해제는 다음 프레임부터이며, 사라진 컴포넌트는 건너뛴다.
// World·컴포넌트 공개 API만 쓰므로 Modular 시험에서도 돈다.
#include "PhysicsBodyFixture.h"

using namespace rocks;
namespace physics_end_physics_tests_file {

using namespace physics_test_support;

namespace {

constexpr usize MaxCalls = 16;

// 받은 콜백 순서다(정적 — 컴포넌트가 직접 쓴다).
struct Calls {
    static inline ObjectHandle order[MaxCalls];
    static inline usize count = 0;
    // 콜백 안에서 할 등록 변경이다(first 콜백이 unregister를 풀고 add를 건다).
    static inline ObjectHandle trigger;
    static inline ObjectHandle unregister;
    static inline ObjectHandle add;
    // 콜백 때 컴포넌트 높이가 body 높이와 같았는지다(결과 반영이 먼저다).
    static inline bool synced = true;

    static void Reset() noexcept {
        count = 0;
        trigger = {};
        unregister = {};
        add = {};
        synced = true;
    }
};

class EndPhysicsProbe final : public SphereComponent {
    ROCKS_NATIVE_TYPE(EndPhysicsProbe, SphereComponent, 0x5e1c7a93d4b2068full,
                      0x91d3f60a2c7e4b85ull)

public:
    explicit EndPhysicsProbe(Allocator& allocator) noexcept : SphereComponent(allocator) {
    }

    void OnEndPhysics() noexcept override {
        if (Calls::count < MaxCalls) {
            Calls::order[Calls::count] = Handle();
        }

        ++Calls::count;
        PhysicsScene* scene = GetWorld().GetPhysicsScene();
        if (scene == nullptr) {
            return;
        }

        auto read = scene->ReadKinematics(BodyHandle());
        if (read && math::Abs(read.Value().location.z - WorldLocation().z) > PositionTolerance) {
            Calls::synced = false;
        }

        if (Handle() == Calls::trigger) {
            (void)scene->SetEndPhysicsCallback(Calls::unregister, false);
            (void)scene->SetEndPhysicsCallback(Calls::add, true);
        }
    }
};

ObjectHandle SpawnProbe(BodyWorldFixture& fixture, double x) noexcept {
    return fixture.SpawnShape<EndPhysicsProbe>([&](EndPhysicsProbe& sphere) noexcept {
        (void)sphere.SetSphereRadius(static_cast<float>(SphereRadius));
        (void)sphere.SetRelativeLocation(Vec3d(x, 0.0, DropHeight));
        sphere.SetSimulatePhysics(true);
    });
}

bool Register(World& world, ObjectHandle component, bool enabled) noexcept {
    return world.GetPhysicsScene()->SetEndPhysicsCallback(component, enabled).IsOk();
}

} // namespace

// 등록 순서대로 결과 반영 뒤에 받는다. 다시 등록해도 자리를 지킨다. 콜백 안 해제·등록은 다음
// 프레임부터다. 파괴된 컴포넌트는 건너뛴다. null handle은 InvalidArgument다.
TEST(PhysicsEndPhysics_OrderAndDeferredChanges) {
    BodyWorldFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto token = RegisterNativeClass<EndPhysicsProbe>(fixture.types);
    REQUIRE(token);
    Calls::Reset();
    const ObjectHandle second = SpawnProbe(fixture, 0.0);
    const ObjectHandle first = SpawnProbe(fixture, SideOffset);
    const ObjectHandle third = SpawnProbe(fixture, SideOffset * 2.0);
    REQUIRE(!first.IsNull() && !second.IsNull() && !third.IsNull());
    REQUIRE(Register(world, first, true));
    REQUIRE(Register(world, second, true));
    REQUIRE(Register(world, first, true));
    CHECK(world.GetPhysicsScene()->SetEndPhysicsCallback({}, true).Error() ==
          ErrorCode::InvalidArgument);
    fixture.Step(1);
    REQUIRE(Calls::count == 2u);
    CHECK(Calls::order[0] == first && Calls::order[1] == second);
    CHECK(Calls::synced);

    // first 콜백이 second를 풀고 third를 건다: 이번 프레임은 그대로, 다음 프레임부터 바뀐다.
    Calls::Reset();
    Calls::trigger = first;
    Calls::unregister = second;
    Calls::add = third;
    fixture.Step(1);
    REQUIRE(Calls::count == 2u);
    CHECK(Calls::order[0] == first && Calls::order[1] == second);
    Calls::Reset();
    fixture.Step(1);
    REQUIRE(Calls::count == 2u);
    CHECK(Calls::order[0] == first && Calls::order[1] == third);

    // 파괴된 컴포넌트는 건너뛰고, 남은 것은 그대로 받는다.
    ObjectHandle firstOwner;
    REQUIRE(world.With<Component>(first, [&](Component& component) noexcept {
        firstOwner = component.GetOwner();
        return Result<void>::Success();
    }));
    REQUIRE(!firstOwner.IsNull());
    REQUIRE(world.DestroyActor(firstOwner));
    // 파괴는 프레임 끝에 마칠 수 있으므로 한 프레임 넘긴 뒤 본다.
    fixture.Step(1);
    Calls::Reset();
    fixture.Step(1);
    REQUIRE(Calls::count == 1u);
    CHECK(Calls::order[0] == third);
    CHECK(Calls::synced);
    (void)world.Shutdown();
    CHECK(fixture.types.Unregister(token.Value()).IsOk());
}

} // namespace physics_end_physics_tests_file
