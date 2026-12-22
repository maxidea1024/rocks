#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionSettings.h>
#include <Collision/CollisionTypes.generated.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Lights/LightingChannels.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveTypes.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/SphereComponent.generated.h>
#include <World/Primitives/SphereComponent.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <World/World.h>

// Primitive와 Shape 필드 편집 시험이다(Docs/Design/EngineRuntime 24.3.10절 — CR8, ERD171): 필드마다
// setter, bounds와 크기, 범위 맞춤, 충돌 profile 편집과 undo, profile이 막는 필드.
#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
namespace world_primitive_edit_tests_file {

using namespace component_edit_test_support;

namespace {

// Shape 기본 profile과 고를 profile 하나다.
constexpr const char* ProfileLayer = R"({ "Collision": { "profiles": [
    { "name": "OverlapAllDynamic", "collisionEnabled": "QueryOnly", "objectTypeName": "WorldDynamic",
      "customResponses": [ { "channel": "Pawn", "response": "Overlap" } ] },
    { "name": "Pawnlike", "collisionEnabled": "QueryAndPhysics", "objectTypeName": "Pawn",
      "customResponses": [ { "channel": "Visibility", "response": "Ignore" } ] } ] } })";
constexpr const char* DefaultProfile = "OverlapAllDynamic";

// 쓸 때 읽어 Apply가 없는 필드다.
constexpr const char* FieldsWithoutApply[] = {"canCharacterStepUpOn_", "ignoreRadialImpulse_",
                                              "ignoreRadialForce_", "returnMaterialOnMove_",
                                              "traceComplexOnMove_"};

// 충돌 profile이 있는 편집 World 하나와 Shape 하나다.
struct PrimitiveRig : ComponentEditTarget {
    PrimitiveRig() noexcept : ownedTypes(ownedAllocator), modules(ownedTypes, ownedAllocator) {
        ready = RegisterWorldTypes(modules).IsOk() &&
                RegisterCollisionTypes(settings.registration).IsOk() &&
                settings.Context().RegisterSettings<CollisionSettings>().IsOk() &&
                settings.Context()
                    .AddLayerText(config::ConfigLayer::Engine, "Engine.json5", "Engine", "<engine>",
                                  StringView(ProfileLayer))
                    .IsOk() &&
                settings.Context().Sync().IsOk();
        WorldDesc desc;
        desc.name = "PrimitiveEdit";
        desc.context = {0x5052494d45444954ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        desc.settings = &settings.Context();
        auto created = UniquePtr<World>::TryMake(ownedAllocator, ownedAllocator, ownedTypes, desc);
        if (!ready || !created) {
            ready = false;
            return;
        }

        ownedWorld = Move(created.Value());
        world = ownedWorld.Get();
        types = &ownedTypes;
        allocator = &ownedAllocator;
        ready = world->Initialize().IsOk();
    }

    ~PrimitiveRig() {
        if (ownedWorld) {
            CHECK(ownedWorld->Shutdown().IsOk());
        }

        ownedWorld.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Add() noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return false;
        }

        auto added = world->AddComponent<T>(actor.Value());
        component = added ? added.Value() : ObjectHandle{};
        type = GeneratedType<T>::Id();
        return !component.IsNull();
    }

    CollisionChannel ObjectType() noexcept {
        return Of<PrimitiveComponent>([](const PrimitiveComponent& target) noexcept {
            return target.GetBodySettings().objectType;
        });
    }

    bool UsesProfile(const char* name) noexcept {
        return Of<PrimitiveComponent>([&](const PrimitiveComponent& target) noexcept {
            return target.CollisionProfileName() == StringView(name);
        });
    }

    // 설정 문맥은 World보다 오래 산다.
    test::config::ConfigFixture settings;
    SystemAllocator ownedAllocator;
    TypeRegistry ownedTypes;
    ModuleRegistration modules;
    UniquePtr<World> ownedWorld;
    bool ready = false;
};

} // namespace

TEST(PrimitiveEdit_EveryEditFieldHasASetter) {
    PrimitiveRig rig;
    REQUIRE(rig.ready);
    CHECK(BrokenEditFields<BoxComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<SphereComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<CapsuleComponent>(rig, FieldsWithoutApply) == 0);
}

// 크기의 편집·undo는 bounds를 바로 바꾼다(bounds 배율은 메시만 쓴다 — StaticMeshLoadTests).
TEST(PrimitiveEdit_SizeMovesTheBounds) {
    PrimitiveRig rig;
    REQUIRE(rig.ready && rig.Add<SphereComponent>());
    const auto radius = [](SphereComponent& sphere) noexcept {
        return sphere.Bounds().sphereRadius;
    };
    REQUIRE(rig.Edit("sphereRadius", 50.0f));
    CHECK(rig.Of<SphereComponent>(radius) == 50.0);
    EditRecorder recorder(rig);
    REQUIRE(rig.Edit("sphereRadius", 80.0f));
    CHECK(rig.Of<SphereComponent>(radius) == 80.0);
    CHECK(recorder.ready && recorder.count == 1);
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<SphereComponent>(radius) == 50.0);
}

TEST(PrimitiveEdit_ClampsToTheUnrealRange) {
    {
        PrimitiveRig rig;
        REQUIRE(rig.ready && rig.Add<BoxComponent>());
        using Box = BoxComponent;
        CHECK(Settles<Box>(rig, "minDrawDistance", -1.0f, 0.0f,
                           [](const Box& box) noexcept { return box.MinDrawDistance(); }));
        CHECK(Settles<Box>(rig, "customDepthStencilValue", 999,
                           PrimitiveComponent::MaxCustomDepthStencilValue,
                           [](const Box& box) noexcept { return box.CustomDepthStencilValue(); }));
        CHECK(Settles<Box>(rig, "boundsScale", -3.0f, PrimitiveComponent::MinBoundsScale,
                           [](const Box& box) noexcept { return box.BoundsScale(); }));
        CHECK(Settles<Box>(
            rig, "bodySettings.linearDamping", -1.0f, 0.0f,
            [](const Box& box) noexcept { return box.GetBodySettings().linearDamping; }));
        CHECK(Settles<Box>(
            rig, "bodySettings.angularDamping", -1.0f, 0.0f,
            [](const Box& box) noexcept { return box.GetBodySettings().angularDamping; }));
        CHECK(
            Settles<Box>(rig, "bodySettings.massScale", -1.0f, MinBodyMassScale,
                         [](const Box& box) noexcept { return box.GetBodySettings().massScale; }));
        CHECK(Settles<Box>(rig, "lineThickness", 4.0f, 4.0f,
                           [](const Box& box) noexcept { return box.LineThickness(); }));
        CHECK(Settles<Box>(rig, "lineThickness", -4.0f, 0.0f,
                           [](const Box& box) noexcept { return box.LineThickness(); }));
        const double height =
            rig.Of<Box>([](const Box& box) noexcept { return box.UnscaledBoxExtent().z; });
        CHECK(Settles<Box>(rig, "boxExtent.x", -8.0, 0.0,
                           [](const Box& box) noexcept { return box.UnscaledBoxExtent().x; }));
        CHECK(rig.Of<Box>([](const Box& box) noexcept { return box.UnscaledBoxExtent().z; }) ==
              height);
        CHECK(Settles<Box>(
            rig, "lightBakeSettings.diffuseBoost", -1.0f, 0.0f,
            [](const Box& box) noexcept { return box.LightBakeSettings().diffuseBoost; }));
    }

    {
        // 편집한 쪽만 맞춘다(UE CapsuleComponent.cpp).
        PrimitiveRig rig;
        REQUIRE(rig.ready && rig.Add<CapsuleComponent>());
        using Capsule = CapsuleComponent;
        const auto radius = [](const Capsule& capsule) noexcept {
            return capsule.UnscaledCapsuleRadius();
        };
        const auto half = [](const Capsule& capsule) noexcept {
            return capsule.UnscaledCapsuleHalfHeight();
        };
        REQUIRE(rig.Edit("capsuleHalfHeight", 90.0f) && rig.Edit("capsuleRadius", 30.0f));
        CHECK(Settles<Capsule>(rig, "capsuleRadius", 200.0f, 90.0f, radius));
        CHECK(rig.Of<Capsule>(half) == 90.0f);
        CHECK(Settles<Capsule>(rig, "capsuleRadius", 30.0f, 30.0f, radius));
        CHECK(Settles<Capsule>(rig, "capsuleHalfHeight", 10.0f, 30.0f, half));
        CHECK(rig.Of<Capsule>(radius) == 30.0f);
    }
}

// profile을 고르면 그 값이 body 자기 값에 들어오고, undo는 둘을 같이 되돌린다. 클래스 기본과 같은
// 이름은 빈 값으로 둔다(기본이 바뀌면 따라간다).
TEST(PrimitiveEdit_ProfileWritesTheBodyValues) {
    PrimitiveRig rig;
    REQUIRE(rig.ready && rig.Add<SphereComponent>());
    CHECK(rig.UsesProfile(DefaultProfile) && rig.ObjectType() == CollisionChannel::WorldDynamic);
    EditRecorder recorder(rig);
    REQUIRE(rig.EditText("collisionProfileName", "Pawnlike"));
    CHECK(recorder.ready && recorder.count == 2);
    CHECK(rig.UsesProfile("Pawnlike") && rig.ObjectType() == CollisionChannel::Pawn);
    REQUIRE(recorder.Undo());
    CHECK(rig.UsesProfile(DefaultProfile) && rig.ObjectType() == CollisionChannel::WorldDynamic);

    REQUIRE(rig.EditText("collisionProfileName", "Pawnlike"));
    REQUIRE(rig.EditText("collisionProfileName", DefaultProfile));
    CHECK(rig.UsesProfile(DefaultProfile) && rig.ObjectType() == CollisionChannel::WorldDynamic);
    PropertyPathBuffer path;
    REQUIRE(rig.PathOf("collisionProfileName", path));
    FieldValue stored(rig.ownedAllocator);
    REQUIRE(
        PathRead(rig.world->Objects(), rig.world->Access(), rig.component, path.View(), stored));
    CHECK(stored.string.IsEmpty());
}

// 채널과 응답은 Custom에서만 편집한다. 나머지 body 값은 profile과 상관없다.
TEST(PrimitiveEdit_ProfileLocksChannelAndResponses) {
    PrimitiveRig rig;
    REQUIRE(rig.ready && rig.Add<SphereComponent>());
    CHECK(!rig.CanEdit("bodySettings.objectType"));
    CHECK(!rig.CanEdit("bodySettings.customResponses"));
    CHECK(rig.CanEdit("bodySettings.linearDamping"));
    CHECK(rig.CanEdit("bodySettings"));
    CHECK(!rig.EditEnum("bodySettings.objectType", CollisionChannel::Vehicle));
    REQUIRE(rig.EditText("collisionProfileName", CustomCollisionProfileName));
    CHECK(rig.CanEdit("bodySettings.objectType"));
    CHECK(rig.CanEdit("bodySettings.customResponses"));
    REQUIRE(rig.EditEnum("bodySettings.objectType", CollisionChannel::Vehicle));
    CHECK(rig.ObjectType() == CollisionChannel::Vehicle);
}

} // namespace world_primitive_edit_tests_file
#endif
