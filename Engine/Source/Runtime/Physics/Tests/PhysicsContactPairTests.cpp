// Physics 모듈 PH10 시험이다(Docs/Design/PhysicsModule 5.4.1절 — Rocks 확장): 접촉 쌍 시작·끝
// 이벤트(componentContactBegan·componentContactEnded)는 컴포넌트 쌍의 실제 접촉 구간마다 시작
// 한 번·끝 한 번이고, 잠듦은 끝이 아니며 상대 파괴·충돌 끔은 끝이다. 알림 표지를 켠 쪽만 받는다.
#include "PhysicsBodyFixture.h"

using namespace rocks;
namespace physics_contact_pair_tests_file {

using namespace physics_test_support;

namespace {

constexpr double BoxHalf = 20.0;
constexpr double LiftHeight = 500.0;
constexpr int MaxFallSteps = 90;
constexpr int MaxEntries = 64;

// 기록 하나다: 받은 컴포넌트, 시작인지, 상대, 시작 hit.
struct Entry {
    bool began = false;
    ObjectHandle self;
    ObjectHandle otherActor;
    ObjectHandle otherComponent;
    HitResult hit;
};

struct Log {
    static inline Entry entries[MaxEntries];
    static inline int count = 0;

    static void Add(const Entry& entry) noexcept {
        if (count < MaxEntries) {
            entries[count] = entry;
        }

        ++count;
    }

    static void Reset() noexcept {
        count = 0;
    }

    static int Count(bool began, ObjectHandle self) noexcept {
        int found = 0;
        for (int index = 0; index < count && index < MaxEntries; ++index) {
            if (entries[index].began == began && entries[index].self == self) {
                ++found;
            }
        }

        return found;
    }

    // self가 받은 기록이 시작부터 시작·끝을 번갈아 가고 상대가 늘 같은지 본다(튐 — 실제 분리 —
    // 마다 끝·시작이 짝을 이룬다).
    static bool Alternates(ObjectHandle self, ObjectHandle other) noexcept {
        if (count > MaxEntries) {
            return false;
        }

        bool expectBegin = true;
        for (int index = 0; index < count; ++index) {
            const Entry& entry = entries[index];
            if (!(entry.self == self)) {
                continue;
            }

            if (entry.began != expectBegin || !(entry.otherComponent == other)) {
                return false;
            }

            expectBegin = !expectBegin;
        }

        return true;
    }

    // self가 받은 시작 수 − 끝 수다(접촉 중이면 1).
    static int Open(ObjectHandle self) noexcept {
        return Count(true, self) - Count(false, self);
    }
};

// 바닥 위에 떨어질 상자 하나를 두고 두 컴포넌트의 접촉 쌍 이벤트를 기록하는 World다.
// World 외부 물리 관찰자가 받은 접촉 시작·끝 통지다(ScriptRuntime 15장 19.13절 f3d — 다른 종류는
// 따로 센다).
struct ExternalLog {
    static inline Entry entries[MaxEntries];
    static inline int count = 0;
    static inline int others = 0;

    static void Reset() noexcept {
        count = 0;
        others = 0;
    }

    static void Record(void*, const ExternalPhysicsNotice& notice) noexcept {
        if (notice.kind != ExternalPhysicsNoticeKind::ContactBegin &&
            notice.kind != ExternalPhysicsNoticeKind::ContactEnd) {
            ++others;
            return;
        }

        if (count < MaxEntries) {
            entries[count] = {notice.kind == ExternalPhysicsNoticeKind::ContactBegin,
                              notice.myComponent, notice.otherActor, notice.otherComponent,
                              notice.hit};
        }

        ++count;
    }
};

struct ContactWorld {
    ContactWorld(bool floorNotifies, bool boxNotifies) noexcept {
        Log::Reset();
        started = fixture.registered && fixture.world && fixture.world->Initialize() &&
                  fixture.world->BeginPlay();
        if (!started) {
            return;
        }

        floor = fixture.SpawnShape<BoxComponent>([floorNotifies](BoxComponent& box) noexcept {
            box.SetMobility(ComponentMobility::Static);
            (void)box.SetBoxExtent(Vec3d(FloorHalfExtent, FloorHalfExtent, FloorHalfThickness));
            (void)box.SetRelativeLocation(Vec3d(0.0, 0.0, -FloorHalfThickness));
            box.SetNotifyRigidBodyCollision(floorNotifies);
        });
        box = fixture.SpawnShape<BoxComponent>([boxNotifies](BoxComponent& shape) noexcept {
            (void)shape.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
            shape.SetSimulatePhysics(true);
            (void)shape.SetRelativeLocation(Vec3d(0.0, 0.0, DropHeight));
            shape.SetNotifyRigidBodyCollision(boxNotifies);
        });
        started = !floor.IsNull() && !box.IsNull();
        if (started) {
            Subscribe(floor);
            Subscribe(box);
        }
    }

    ~ContactWorld() {
        Log::Reset();
    }

    void Subscribe(ObjectHandle component) noexcept {
        (void)fixture.world->With<PrimitiveComponent>(
            component, [&](PrimitiveComponent& primitive) noexcept {
                (void)primitive.componentContactBegan.TryAddLambda(
                    [](WeakObjectRef<PrimitiveComponent> self, WeakObjectRef<Actor> otherActor,
                       WeakObjectRef<PrimitiveComponent> otherComponent,
                       const HitResult& hit) noexcept {
                        Log::Add({true, self.Handle(), otherActor.Handle(), otherComponent.Handle(),
                                  hit});
                    });
                (void)primitive.componentContactEnded.TryAddLambda(
                    [](WeakObjectRef<PrimitiveComponent> self, WeakObjectRef<Actor> otherActor,
                       WeakObjectRef<PrimitiveComponent> otherComponent) noexcept {
                        Log::Add({false,
                                  self.Handle(),
                                  otherActor.Handle(),
                                  otherComponent.Handle(),
                                  {}});
                    });
            });
    }

    ObjectHandle Owner(ObjectHandle component) noexcept {
        auto owner = fixture.world->With<Component>(
            component, [](Component& value) noexcept { return value.GetOwner(); });
        return owner ? owner.Value() : ObjectHandle{};
    }

    // 첫 기록이 날 때까지 스텝을 돈다.
    void StepUntilContact() noexcept {
        for (int step = 0; step < MaxFallSteps && Log::count == 0; ++step) {
            fixture.Step(1);
        }
    }

    // 상자가 잠들 때까지 머물고, 잠든 뒤에도 더 머물러 기록이 늘지 않는지 본다(잠듦은 끝이
    // 아니다). 잠든 채 기록 수가 그대로면 참이다.
    bool SettleAsleep() noexcept {
        fixture.Step(SettleSteps);
        if (fixture.Kinematics(box).awake) {
            return false;
        }

        const int settled = Log::count;
        fixture.Step(FallSteps);
        return !fixture.Kinematics(box).awake && Log::count == settled;
    }

    BodyWorldFixture fixture;
    bool started = false;
    ObjectHandle floor;
    ObjectHandle box;
};

} // namespace

// 떨어진 상자가 바닥에 닿으면 첫 기록이 시작(상대 바닥, 법선 위)이다. 튀어 떨어지면 끝·시작이
// 번갈아 나고 잠들 때 마지막은 시작이다. 잠든 뒤에는 더 나지 않는다. 들어 올리면 끝 한 번이다.
TEST(PhysicsContactPair_BeginsAlternateSleepKeepsLiftEnds) {
    ContactWorld scene(false, true);
    REQUIRE(scene.started);
    scene.StepUntilContact();
    REQUIRE(Log::count == 1);
    const Entry& began = Log::entries[0];
    CHECK(began.began);
    CHECK(began.self == scene.box);
    CHECK(began.otherComponent == scene.floor);
    CHECK(began.otherActor == scene.Owner(scene.floor));
    CHECK(began.hit.component == scene.floor);
    CHECK(began.hit.blockingHit);
    CHECK(began.hit.impactNormal.z > 0.0);

    REQUIRE(scene.SettleAsleep());
    CHECK(Log::Alternates(scene.box, scene.floor));
    CHECK(Log::Open(scene.box) == 1);
    const int settled = Log::count;

    REQUIRE(scene.fixture.world->With<BoxComponent>(scene.box, [](BoxComponent& shape) noexcept {
        return shape.SetWorldLocationAndRotation(Vec3d(0.0, 0.0, LiftHeight), Quatd());
    }));
    scene.fixture.Step(1);
    REQUIRE(Log::count == settled + 1);
    const Entry& ended = Log::entries[settled];
    CHECK(!ended.began);
    CHECK(ended.self == scene.box);
    CHECK(ended.otherComponent == scene.floor);
    CHECK(ended.otherActor == scene.Owner(scene.floor));
}

// World 외부 물리 관찰자(f3d): 접촉 시작·끝 이벤트마다 같은 쪽·상대·순서의 통지가 하나씩 나고,
// 시작 통지는 그 hit를 값으로 갖는다(끝은 기본값). 알림을 켠 쪽만 받는다.
TEST(PhysicsContactPair_ExternalObserverMirrorsContactEvents) {
    ContactWorld scene(false, true);
    REQUIRE(scene.started);
    ExternalLog::Reset();
    scene.fixture.world->SetExternalPhysicsObserver(&ExternalLog::Record, nullptr);
    scene.StepUntilContact();
    REQUIRE(scene.SettleAsleep());
    REQUIRE(scene.fixture.world->With<BoxComponent>(scene.box, [](BoxComponent& shape) noexcept {
        return shape.SetWorldLocationAndRotation(Vec3d(0.0, 0.0, LiftHeight), Quatd());
    }));
    scene.fixture.Step(1);
    scene.fixture.world->SetExternalPhysicsObserver(nullptr, nullptr);
    REQUIRE(Log::count >= 2);
    REQUIRE(ExternalLog::count == Log::count);
    for (int index = 0; index < Log::count && index < MaxEntries; ++index) {
        const Entry& event = Log::entries[index];
        const Entry& notice = ExternalLog::entries[index];
        CHECK(notice.began == event.began);
        CHECK(notice.self == event.self);
        CHECK(notice.self == scene.box);
        CHECK(notice.otherActor == event.otherActor);
        CHECK(notice.otherComponent == scene.floor);
        CHECK(notice.hit.blockingHit == event.began);
        if (event.began) {
            CHECK(notice.hit.component == event.hit.component);
            CHECK(notice.hit.impactNormal.z == event.hit.impactNormal.z);
        }
    }
}

// 잠든 상자 아래 바닥을 파괴하면 상자에 끝이다(body 없어짐 — 파괴는 프레임 끝에 처리되므로 그
// 다음 스텝이다).
TEST(PhysicsContactPair_DestroyedFloorEnds) {
    ContactWorld scene(false, true);
    REQUIRE(scene.started);
    scene.StepUntilContact();
    REQUIRE(Log::count == 1);
    REQUIRE(scene.SettleAsleep());
    REQUIRE(Log::Open(scene.box) == 1);
    const int settled = Log::count;
    REQUIRE(scene.fixture.world->DestroyActor(scene.Owner(scene.floor)));
    scene.fixture.Step(1);
    CHECK(Log::count == settled);
    scene.fixture.Step(1);
    REQUIRE(Log::count == settled + 1);
    CHECK(!Log::entries[settled].began);
    CHECK(Log::entries[settled].self == scene.box);
    CHECK(Log::entries[settled].otherComponent == scene.floor);
    CHECK(Log::Open(scene.box) == 0);
}

// 잠든 채 바닥 충돌을 QueryOnly로 바꾸면 끝이다(부분이 접촉에 끼지 않는다).
TEST(PhysicsContactPair_FloorQueryOnlyEnds) {
    ContactWorld scene(false, true);
    REQUIRE(scene.started);
    scene.StepUntilContact();
    REQUIRE(Log::count == 1);
    REQUIRE(scene.SettleAsleep());
    REQUIRE(Log::Open(scene.box) == 1);
    const int settled = Log::count;
    REQUIRE(scene.fixture.world->With<BoxComponent>(scene.floor, [](BoxComponent& shape) noexcept {
        return shape.SetCollisionEnabled(CollisionEnabled::QueryOnly);
    }));
    scene.fixture.Step(1);
    REQUIRE(Log::count == settled + 1);
    CHECK(!Log::entries[settled].began);
    CHECK(Log::entries[settled].self == scene.box);
    CHECK(Log::entries[settled].otherComponent == scene.floor);
    // 끝난 쌍은 다시 시작하지 않는다(바닥이 접촉에 끼지 않는다).
    scene.fixture.Step(FallSteps);
    CHECK(Log::count == settled + 1);
}

// 알림을 끈 쪽은 받지 않는다: 바닥만 켜면 바닥만 받는다(법선은 바닥 기준 — 아래).
TEST(PhysicsContactPair_OnlyNotifyingSideReceives) {
    ContactWorld scene(true, false);
    REQUIRE(scene.started);
    scene.StepUntilContact();
    REQUIRE(Log::count == 1);
    CHECK(Log::entries[0].began);
    CHECK(Log::entries[0].self == scene.floor);
    CHECK(Log::entries[0].otherComponent == scene.box);
    CHECK(Log::entries[0].otherActor == scene.Owner(scene.box));
    CHECK(Log::entries[0].hit.impactNormal.z < 0.0);
    REQUIRE(scene.SettleAsleep());
    CHECK(Log::Alternates(scene.floor, scene.box));
    CHECK(Log::Count(true, scene.box) == 0);
    CHECK(Log::Count(false, scene.box) == 0);
}

// 양쪽이 켜면 같은 스텝에 양쪽이 시작을 받고, 끝도 양쪽이 받는다.
TEST(PhysicsContactPair_BothSidesReceive) {
    ContactWorld scene(true, true);
    REQUIRE(scene.started);
    scene.StepUntilContact();
    REQUIRE(Log::count == 2);
    CHECK(Log::Count(true, scene.box) == 1);
    CHECK(Log::Count(true, scene.floor) == 1);
    REQUIRE(scene.SettleAsleep());
    CHECK(Log::Alternates(scene.box, scene.floor));
    CHECK(Log::Alternates(scene.floor, scene.box));
    CHECK(Log::Open(scene.box) == 1);
    CHECK(Log::Open(scene.floor) == 1);
    const int settled = Log::count;
    REQUIRE(scene.fixture.world->With<BoxComponent>(scene.box, [](BoxComponent& shape) noexcept {
        return shape.SetWorldLocationAndRotation(Vec3d(0.0, 0.0, LiftHeight), Quatd());
    }));
    scene.fixture.Step(1);
    REQUIRE(Log::count == settled + 2);
    CHECK(Log::Open(scene.box) == 0);
    CHECK(Log::Open(scene.floor) == 0);
}

} // namespace physics_contact_pair_tests_file
