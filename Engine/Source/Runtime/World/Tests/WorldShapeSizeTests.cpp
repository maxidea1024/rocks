#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Base/TypeTraits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/SphereComponent.generated.h>
#include <World/Primitives/SphereComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldTypes.h>

// 모양 크기 변경 시험이다(Docs/Design/EngineRuntime 24.3.6절, Docs/Design/WorldEditing 3.1절 3항):
// 실행 중 API와 편집·실행 취소가 bounds를 고치고 직계 자식에게 한 번 알리는지, 캡슐 편집이 고친
// 필드만 자르는지를 본다.
using namespace rocks;

namespace world_shape_size_tests_file {

namespace {

// 부모 모양이 바뀐 횟수와, 그때 읽은 부모의 반 크기를 적는다.
class ShapeListener final : public SceneComponent {
    ROCKS_NATIVE_TYPE(ShapeListener, SceneComponent, 0x6d1f0a93c85e4b27ull, 0xa4e97c2b51d8036full)

public:
    explicit ShapeListener(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    uint32 changes = 0;
    Vec3d parentExtent;

protected:
    void OnParentShapeChanged() noexcept override {
        ++changes;
        (void)GetWorld().With<PrimitiveComponent>(
            Parent(),
            [&](PrimitiveComponent& parent) noexcept { parentExtent = parent.Bounds().boxExtent; });
    }
};

class ShapeActor final : public Actor {
    ROCKS_NATIVE_TYPE(ShapeActor, Actor, 0x3c70b8e4f21d4a95ull, 0x8b16d5930ea7f24cull)

public:
    explicit ShapeActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

struct Fixture {
    explicit Fixture(WorldKind kind) noexcept : types(allocator), modules(types, allocator) {
        if (!RegisterWorldTypes(modules)) {
            return;
        }

        auto listenerToken = RegisterNativeClass<ShapeListener>(types);
        auto actorToken = RegisterNativeClass<ShapeActor>(types);
        if (!listenerToken || !actorToken) {
            return;
        }

        tokens[0] = listenerToken.Value();
        tokens[1] = actorToken.Value();
        registered = true;
        WorldDesc desc;
        desc.name = "ShapeSizes";
        desc.context = {0x53485a45ull, 1u};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made && made.Value()->Initialize()) {
            world = Move(made.Value());
        }
    }

    ~Fixture() noexcept {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            world.Reset();
        }

        if (registered) {
            CHECK(types.Unregister(tokens[1]).IsOk());
            CHECK(types.Unregister(tokens[0]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // Shape를 root로 갖는 Actor와, 그 자식·손자 listener를 만든다.
    template <class Shape>
    bool Build() noexcept {
        auto actor = world->SpawnActor<ShapeActor>();
        if (!actor) {
            return false;
        }

        auto made = world->AddComponent<Shape>(actor.Value());
        auto first = world->AddComponent<ShapeListener>(actor.Value());
        auto second = world->AddComponent<ShapeListener>(actor.Value());
        if (!made || !first || !second) {
            return false;
        }

        shape = made.Value();
        child = first.Value();
        grandchild = second.Value();
        const auto attach = [&](ObjectHandle component, ObjectHandle parent) noexcept {
            return world
                ->With<SceneComponent>(
                    component,
                    [&](SceneComponent& scene) noexcept { return scene.AttachTo(parent); })
                .IsOk();
        };
        return attach(child, shape) && attach(grandchild, child);
    }

    uint32 Changes(ObjectHandle listener) noexcept {
        auto changes = world->With<ShapeListener>(
            listener, [](ShapeListener& value) noexcept { return value.changes; });
        CHECK(changes);
        return changes ? changes.Value() : NumericLimits<uint32>::Max();
    }

    Vec3d SeenExtent() noexcept {
        auto extent = world->With<ShapeListener>(
            child, [](ShapeListener& value) noexcept { return value.parentExtent; });
        CHECK(extent);
        return extent ? extent.Value() : Vec3d();
    }

#if ROCKS_WITH_EDITOR_DATA
    // Inspector와 같은 길로 필드를 쓴다. 상자의 성분은 Float64, 반지름과 높이는 Float32다.
    template <class Shape>
    Result<EditOutcome> Edit(const char* field, double value) noexcept {
        auto type = types.Acquire(ObjectTypeIdOf<Shape>());
        PropertyPathBuffer path;
        if (!type || !ParsePropertyPath(type.Value(), StringView(field), path)) {
            return Result<EditOutcome>::Failure(ErrorCode::NotFound);
        }

        FieldValue written(allocator);
        if constexpr (IsSameV<Shape, BoxComponent>) {
            written.kind = ValueKind::Float64;
            written.float64 = value;
        } else {
            written.kind = ValueKind::Float32;
            written.float32 = static_cast<float>(value);
        }

        const ObjectHandle targets[] = {shape};
        return EditField(world->Objects(), world->Access(), targets, path.View(), written,
                         EditChangeKind::Committed, EditOrigin::User);
    }
#endif

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[2];
    bool registered = false;
    UniquePtr<World> world;
    ObjectHandle shape;
    ObjectHandle child;
    ObjectHandle grandchild;
};

} // namespace

// 실행 중 API는 바로 알린다. 같은 값과 거부된 값은 알리지 않고, 손자에게는 가지 않는다.
TEST(WorldShapeSize_RuntimeSettersNotifyChildren) {
    {
        Fixture fixture(WorldKind::Game);
        REQUIRE(fixture.world);
        REQUIRE(fixture.Build<BoxComponent>());
        REQUIRE(fixture.world->With<BoxComponent>(fixture.shape, [](BoxComponent& box) noexcept {
            CHECK(box.SetBoxExtent(Vec3d(10.0, 20.0, 30.0)));
            CHECK(box.SetBoxExtent(Vec3d(10.0, 20.0, 30.0)));
            CHECK(!box.SetBoxExtent(Vec3d(-1.0, 20.0, 30.0)));
        }));
        CHECK(fixture.Changes(fixture.child) == 1);
        CHECK(fixture.Changes(fixture.grandchild) == 0);
        CHECK(fixture.SeenExtent() == Vec3d(10.0, 20.0, 30.0));
        CHECK(fixture.world->DeferredEditEffectCount() == 0);
    }

    {
        Fixture fixture(WorldKind::Game);
        REQUIRE(fixture.world);
        REQUIRE(fixture.Build<SphereComponent>());
        REQUIRE(fixture.world->With<SphereComponent>(
            fixture.shape,
            [](SphereComponent& sphere) noexcept { CHECK(sphere.SetSphereRadius(75.0f)); }));
        CHECK(fixture.Changes(fixture.child) == 1);
        CHECK(fixture.SeenExtent() == Vec3d(75.0, 75.0, 75.0));
    }

    // 두 필드를 함께 바꾸는 캡슐도 한 번이다. 지금 반 높이보다 큰 반지름과, 지금 반지름보다 작은
    // 반 높이가 모두 그대로 들어간다.
    Fixture fixture(WorldKind::Game);
    REQUIRE(fixture.world);
    REQUIRE(fixture.Build<CapsuleComponent>());
    REQUIRE(fixture.world->With<CapsuleComponent>(
        fixture.shape, [](CapsuleComponent& capsule) noexcept {
            CHECK(capsule.SetCapsuleSize(100.0f, 150.0f));
            CHECK(capsule.UnscaledCapsuleRadius() == 100.0f);
            CHECK(capsule.UnscaledCapsuleHalfHeight() == 150.0f);
            CHECK(capsule.SetCapsuleSize(5.0f, 8.0f));
            CHECK(capsule.UnscaledCapsuleRadius() == 5.0f);
            CHECK(capsule.UnscaledCapsuleHalfHeight() == 8.0f);
        }));
    CHECK(fixture.Changes(fixture.child) == 2);
    CHECK(fixture.SeenExtent() == Vec3d(5.0, 5.0, 8.0));
    CHECK(fixture.world->DeferredEditEffectCount() == 0);
}

#if ROCKS_WITH_EDITOR_DATA

// 편집은 받아들여지고, 효과는 flush가 한 번에 한다. 실행 취소도 같은 길로 자식에게 알린다.
TEST(WorldShapeSize_EditAndUndoNotifyChildren) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.world);
    REQUIRE(fixture.Build<BoxComponent>());
    World& world = *fixture.world;
    auto type = fixture.types.Acquire(ObjectTypeIdOf<BoxComponent>());
    PropertyPathBuffer path;
    REQUIRE(type);
    REQUIRE(ParsePropertyPath(type.Value(), StringView("boxExtent"), path));
    const Guid field = path.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), fixture.shape, field, before));

    auto edited = fixture.Edit<BoxComponent>("boxExtent.x", 200.0);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);
    REQUIRE(fixture.Edit<BoxComponent>("boxExtent.z", 50.0));
    CHECK(fixture.Changes(fixture.child) == 0);
    CHECK(world.DeferredEditEffectCount() == 1);
    world.FlushDeferredEditEffects();
    CHECK(fixture.Changes(fixture.child) == 1);
    CHECK(fixture.SeenExtent() == Vec3d(200.0, 32.0, 50.0));

    const Guid fields[] = {field};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget targets[] = {
        {fixture.shape, Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets, 1)));
    world.FlushDeferredEditEffects();
    CHECK(fixture.Changes(fixture.child) == 2);
    CHECK(fixture.SeenExtent() == Vec3d(32.0, 32.0, 32.0));

    // 실행 중 API는 편집이 미뤄 둔 효과까지 대신하므로, flush가 다시 알리지 않는다.
    REQUIRE(fixture.Edit<BoxComponent>("boxExtent.x", 64.0));
    REQUIRE(world.With<BoxComponent>(fixture.shape, [](BoxComponent& box) noexcept {
        return box.SetBoxExtent(Vec3d(8.0, 8.0, 8.0));
    }));
    CHECK(fixture.Changes(fixture.child) == 3);
    world.FlushDeferredEditEffects();
    CHECK(fixture.Changes(fixture.child) == 3);
}

// 구의 반지름 편집도 flush 때 한 번 알린다.
TEST(WorldShapeSize_SphereEditNotifiesOnFlush) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.world);
    REQUIRE(fixture.Build<SphereComponent>());
    REQUIRE(fixture.Edit<SphereComponent>("sphereRadius", 50.0));
    REQUIRE(fixture.Edit<SphereComponent>("sphereRadius", 75.0));
    CHECK(fixture.Changes(fixture.child) == 0);
    CHECK(fixture.world->DeferredEditEffectCount() == 1);
    fixture.world->FlushDeferredEditEffects();
    CHECK(fixture.Changes(fixture.child) == 1);
    CHECK(fixture.SeenExtent() == Vec3d(75.0, 75.0, 75.0));
}

// 캡슐 편집은 고친 필드만 자른다(UE PostEditChangeProperty). 기본은 반지름 22, 반 높이 44다.
TEST(WorldShapeSize_CapsuleEditClampsEditedField) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.world);
    REQUIRE(fixture.Build<CapsuleComponent>());
    const auto check = [&](float radius, float halfHeight) noexcept {
        REQUIRE(fixture.world->With<CapsuleComponent>(
            fixture.shape, [&](CapsuleComponent& capsule) noexcept {
                CHECK(capsule.UnscaledCapsuleRadius() == radius);
                CHECK(capsule.UnscaledCapsuleHalfHeight() == halfHeight);
            }));
    };
    REQUIRE(fixture.Edit<CapsuleComponent>("capsuleRadius", 30.0));
    check(30.0f, 44.0f);
    REQUIRE(fixture.Edit<CapsuleComponent>("capsuleRadius", 90.0));
    check(44.0f, 44.0f);
    REQUIRE(fixture.Edit<CapsuleComponent>("capsuleHalfHeight", 10.0));
    check(44.0f, 44.0f);
    REQUIRE(fixture.Edit<CapsuleComponent>("capsuleHalfHeight", 80.0));
    check(44.0f, 80.0f);
    CHECK(fixture.Changes(fixture.child) == 0);
    fixture.world->FlushDeferredEditEffects();
    CHECK(fixture.Changes(fixture.child) == 1);
    CHECK(fixture.SeenExtent() == Vec3d(44.0, 44.0, 80.0));
}

#endif

} // namespace world_shape_size_tests_file
